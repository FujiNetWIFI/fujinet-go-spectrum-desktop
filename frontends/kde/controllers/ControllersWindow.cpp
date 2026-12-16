/*
 * ControllersWindow -- see ControllersWindow.h.
 *
 * The running model's case, drawn from the session's layout (zxsession_controls_layout,
 * in units of one key pitch): the case strip in the model's colours with its
 * badge, the rainbow flash, heatsink, datacorder or 3" drive, the RESET and
 * POWER buttons, the FujiNet card's NMI button and FujiNet | SpectraNet slide
 * switch, and below it two Competition Pro joysticks (the user's photo) under
 * the sockets they are plugged into, each with a box for its interface. Parts
 * are hit-tested with zxsession_controls_hit, so every frontend shows the same
 * parts in the same places.
 *
 * A press on an arrow or FIRE holds it while the mouse is down
 * (zxsession_pointer_press); a drag from a stick's middle holds the direction
 * it points (zxsession_stick_from_vector, eight ways). Dragging off a part
 * lets it go. What the machine sees held -- host keyboard, gamepads and this
 * window -- is lit in the accent, so the window doubles as an input tester.
 * Keys typed with it active go to the Spectrum as in the main window.
 *
 * FIXED SIZE: the drawing is a fixed number of pixels per layout unit, Map
 * legends are fitted into their parts, and gamepad names are elided, so
 * neither Map mode nor a long name resizes the window. A singleton, hidden
 * rather than destroyed, so a half-done remap survives closing it. A timer
 * runs only while it is visible.
 *
 * MAP MODE: Map arms a two-step rebind -- click a part (an arrow, FIRE, RESET,
 * POWER, NMI, the switch, or one of the app's actions along the bottom), then
 * press a host key or a gamepad button. The keys of the Spectrum's own
 * keyboard are mapped in the Keyboard window. Rebinding steals the key from
 * whatever held it (named in the hint). Escape cancels; while Map is armed
 * nothing is typed into the Spectrum. "Show bindings" draws each part's key
 * and button in place of its legend.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ControllersWindow.h"

#include <cmath>
#include <cstdlib>

#include <QCheckBox>
#include <QAbstractItemView>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPolygonF>
#include <QPushButton>
#include <QRadialGradient>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>

#include <functional>
#include <utility>
#include <vector>

#include "../FujiNetWindows.h"
#include "../KeyForward.h"
#include "../debugger/DebuggerWindow.h"
#include "../help/HelpWindow.h"
#include "KeyboardWindow.h"

namespace {

constexpr qreal kUnit = 36.0;        /* pixels per layout unit (one key pitch) */
constexpr int kPadX = 16;            /* the margin round the layout */
constexpr int kTop = 12;             /* where the layout's origin sits */
constexpr int kCombo = 40;           /* the joystick interface boxes under the sticks */
constexpr int kBottom = 44;          /* room for the app's actions in Map mode */
constexpr int kMaxPadRows = 3;

QColor rgb(unsigned v) { return QColor((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff); }

const QColor kInk(0xD8, 0xD4, 0xCC);       /* light text on a dark part */
const QColor kPlate(0x3B, 0x3A, 0x39);     /* an app action's resting face */
const QColor kPlateEdge(0x1A, 0x19, 0x19);

QString local(const char *s) { return QString::fromUtf8(s ? s : ""); }

QFont scaledFont(QFont f, qreal scale, bool bold = false)
{
    f.setPointSizeF((f.pointSizeF() > 0 ? f.pointSizeF() : 10) * scale);
    f.setBold(bold);
    return f;
}

/* Lines centred in r, the font shrunk until they fit. */
void drawFitted(QPainter &p, const QRectF &r, const QString &text, QFont f)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (;;) {
        const QFontMetricsF fm(f);
        qreal w = 0;
        for (const QString &l : lines) w = qMax(w, fm.horizontalAdvance(l));
        if ((w <= r.width() && fm.lineSpacing() * lines.size() <= r.height() + 2) || f.pointSizeF() <= 5.0)
            break;
        f.setPointSizeF(f.pointSizeF() - 0.5);
    }
    p.setFont(f);
    p.drawText(r, Qt::AlignCenter, text);
}

QString keyName(zxsession *s, int target)
{
    const zx_binding b = zxsession_binding_get(s, target);
    char key[48] = "";
    if (b.keysym) zxsession_keysym_name(b.keysym, key, sizeof key);
    return local(key);
}

/* A part's binding as Map mode shows it: the key over the gamepad button. */
QString bindingText(zxsession *s, int target)
{
    const zx_binding b = zxsession_binding_get(s, target);
    const QString key = keyName(s, target);
    QString text = key.isEmpty() ? QStringLiteral("—") : key;
    if (b.button != ZX_PAD_BTN_NONE) text += QLatin1Char('\n') + local(zx_pad_button_name(b.button));
    return text;
}

QString bindingTip(zxsession *s, int target)
{
    const zx_binding b = zxsession_binding_get(s, target);
    const QString key = keyName(s, target);
    QString tip = QStringLiteral("%1: %2").arg(local(zx_target_name(target)),
                                               key.isEmpty() ? QStringLiteral("no key") : key);
    if (b.button != ZX_PAD_BTN_NONE) tip += QStringLiteral(", ") + local(zx_pad_button_name(b.button));
    return tip;
}

/* ---- ElidedLabel ------------------------------------------------------------ */

/* A label that never widens the window: one line elides, more wrap into a
 * fixed height. */
class ElidedLabel : public QWidget {
public:
    explicit ElidedLabel(bool dim, int lines = 1) : m_dim(dim), m_lines(lines)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    void setText(const QString &text)
    {
        if (text == m_text) return;
        m_text = text;
        update();
    }
    QSize sizeHint() const override { return QSize(0, fontMetrics().lineSpacing() * m_lines); }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setPen(m_dim ? QColor(Qt::gray) : palette().color(QPalette::WindowText));
        if (m_lines > 1)
            p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, m_text);
        else
            p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
    }

private:
    QString m_text;
    bool m_dim;
    int m_lines;
};

/* ---- SkinWidget: the model's case, the card's controls and two joysticks ------------------ */

class SkinWidget : public QWidget {
public:
    /* onPick: a part was chosen in Map mode (its target); onHint: a message for the hint line */
    SkinWidget(zxsession *session, std::function<void(int)> onPick, std::function<void(const QString &)> onHint)
        : m_session(session), m_onPick(std::move(onPick)), m_onHint(std::move(onHint))
    {
        setFocusPolicy(Qt::NoFocus);
        setMouseTracking(false);
        /* each joystick's interface, under it */
        for (int port = 0; port < ZX_PLAYERS; ++port) {
            auto *box = new QComboBox(this);
            box->setFocusPolicy(Qt::NoFocus);
            for (int t = 0; t < ZX_JOYTYPE_COUNT; ++t) box->addItem(local(zx_joytype_name(t)), t);
            box->setToolTip(QStringLiteral("What the machine sees joystick %1 as").arg(port + 1));
            connect(box, &QComboBox::activated, this, [this, port, box](int idx) {
                zxsession_set_joy_type(m_session, port, box->itemData(idx).toInt());
                load();
                update();
            });
            m_joyBox[port] = box;
        }
        load();
    }

    /* Redraw for the model or the port types now in force. */
    void reload()
    {
        releaseAll();
        load();
        update();
    }

    /* Lets go of everything the mouse holds (also on focus loss and rebuild). */
    void releaseAll()
    {
        if (m_hold == Stick && m_dragPort >= 0) zxsession_pointer_joy(m_session, m_dragPort, 0);
        if (m_hold == Part && m_holdTarget >= 0) release(m_holdIdx, false);
        m_holdTarget = -1;
        m_holdIdx = -1;
        m_dragPort = -1;
        m_stickMask = 0;
        m_hold = None;
        update();
    }

    /* -2 idle, -1 armed, >= 0 waiting for a key or pad button for that target */
    void setMap(int state)
    {
        m_map = state;
        update();
    }
    void setShowBindings(bool on)
    {
        m_showBindings = on;
        update();
    }

    /* What the machine sees held (keyboard, gamepads, the mouse) and the
     * card's mode; repaints only on a change. */
    void pollHeld()
    {
        bool changed = false;
        if (zxsession_machine(m_session) != m_machineShown) {
            load();
            changed = true;
        }
        for (int i = 0; i < m_n; ++i) {
            const zx_control &c = m_layout[i];
            const char on = c.target >= 0 && c.target < ZX_TARGET_SYSACT(0) && zxsession_target_held(m_session, c.target) != 0;
            if (on != m_lit[(size_t)i]) {
                m_lit[(size_t)i] = on;
                changed = true;
            }
        }
        const int mode = cardMode();
        if (mode != m_cardShown) {
            m_cardShown = mode;
            changed = true;
        }
        for (int port = 0; port < ZX_PLAYERS; ++port) {
            const int idx = m_joyBox[port]->findData(zxsession_joy_type(m_session, port));
            if (idx >= 0 && idx != m_joyBox[port]->currentIndex() && !m_joyBox[port]->view()->isVisible()) {
                m_joyBox[port]->setCurrentIndex(idx);
                load();
                changed = true;
            }
        }
        if (changed) update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        const int machine = this->machine();
        uint32_t cbody, cedge, ctext;
        zx_case_colours(machine, &cbody, &cedge, &ctext);
        for (int i = 0; i < m_n; ++i) {
            const zx_control &c = m_layout[i];
            const QRectF r = rectOf(i);
            switch (c.kind) {
            case ZX_CTL_CASE: paintCase(p, r, rgb(cbody), rgb(cedge)); break;
            case ZX_CTL_BADGE: paintBadge(p, r, local(c.label), rgb(ctext)); break;
            case ZX_CTL_RAINBOW: paintRainbow(p, r); break;
            case ZX_CTL_GRILLE: paintGrille(p, r, rgb(cbody)); break;
            case ZX_CTL_TAPE: paintTape(p, r, rgb(cbody)); break;
            case ZX_CTL_DRIVE: paintDrive(p, r, rgb(cbody)); break;
            case ZX_CTL_BUTTON: paintButton(p, i, rgb(cbody), rgb(ctext)); break;
            case ZX_CTL_CARD_BUTTON: paintCardButton(p, i); break;
            case ZX_CTL_MODE_SWITCH: paintSwitch(p, i); break;
            case ZX_CTL_SOCKET: paintSocket(p, r, local(c.label)); break;
            case ZX_CTL_CAPTION:
                p.setPen(palette().color(QPalette::WindowText));
                p.setFont(scaledFont(font(), 0.95, true));
                p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, local(c.label));
                break;
            case ZX_CTL_JOY_BASE: paintBase(p, r); break;
            case ZX_CTL_STICK: paintStick(p, i); break;
            case ZX_CTL_JOY_DIR: paintArrow(p, i); break;
            case ZX_CTL_JOY_FIRE: paintFire(p, i); break;
            default: break;
            }
        }
        paintActions(p);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        const QPointF pos = e->position();
        if (m_map != -2) {
            pick(pos);
            return;
        }
        if (m_hold != None) return;          /* one thing at a time */
        const int idx = hitAt(pos);
        if (idx < 0) return;
        const zx_control &c = m_layout[idx];
        if (c.kind == ZX_CTL_STICK) {
            m_hold = Stick;
            m_dragPort = c.port;
            m_stickIdx = idx;
            setStick(pos);
        } else if (c.target >= 0) {
            m_hold = Part;
            m_holdIdx = idx;
            m_holdTarget = c.target;
            press(idx);
        }
        update();
    }

    /* Dragging off a part lets it go (and back on, holds it again); on the
     * stick it moves from one direction to the next. */
    void mouseMoveEvent(QMouseEvent *e) override
    {
        const QPointF pos = e->position();
        if (m_hold == Stick) {
            setStick(pos);
        } else if (m_hold == Part) {
            const bool on = hitAt(pos) == m_holdIdx;
            const zx_control &c = m_layout[m_holdIdx];
            if (on && m_holdTarget < 0) {
                m_holdTarget = c.target;
                press(m_holdIdx);
            } else if (!on && m_holdTarget >= 0) {
                release(m_holdIdx, false);
                m_holdTarget = -1;
            }
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        if (m_hold == Part && m_holdTarget >= 0) {
            release(m_holdIdx, true);   /* a click: the button's action */
            m_holdTarget = -1;
        }
        if (m_hold != None) releaseAll();
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ToolTip) {
            auto *he = static_cast<QHelpEvent *>(e);
            const QString tip = tipAt(he->pos());
            if (tip.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(he->globalPos(), tip, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    enum Hold { None, Part, Stick };

    int machine() const { return zxsession_machine(m_session); }

    /* the card's mode as the switch shows it: -1 no card */
    int cardMode() const
    {
        if (zxsession_card_mode(m_session) == ZX_CARD_OFF) return -1;
        const int running = zxsession_card_running_mode(m_session);
        return running == ZX_CARD_OFF ? zxsession_card_mode(m_session) : running;
    }

    void load()
    {
        float w = 0, h = 0;
        m_layout = zxsession_controls_layout(m_session, machine(), &m_n, &w, &h);
        m_lit.assign((size_t)m_n, 0);
        m_cardShown = cardMode();
        m_machineShown = machine();
        m_layoutH = h;
        setFixedSize(qCeil(w * kUnit) + 2 * kPadX, kTop + qCeil(h * kUnit) + kCombo + kBottom);
        /* the interface boxes sit under each joystick */
        for (int port = 0; port < ZX_PLAYERS; ++port) {
            for (int i = 0; i < m_n; ++i) {
                const zx_control &c = m_layout[i];
                if (c.kind == ZX_CTL_JOY_BASE && c.port == port) {
                    const QRectF r = rectOf(i);
                    m_joyBox[port]->setGeometry(qRound(r.left()), qRound(r.bottom()) + 6, qRound(r.width()), 26);
                }
            }
            const int idx = m_joyBox[port]->findData(zxsession_joy_type(m_session, port));
            if (idx >= 0) m_joyBox[port]->setCurrentIndex(idx);
        }
    }

    QRectF rectOf(int i) const
    {
        const zx_control &c = m_layout[i];
        return QRectF(kPadX + c.x * kUnit, kTop + c.y * kUnit, c.w * kUnit, c.h * kUnit);
    }

    int hitAt(const QPointF &pos) const
    {
        return zxsession_controls_hit(m_session, machine(), float((pos.x() - kPadX) / kUnit),
                                      float((pos.y() - kTop) / kUnit));
    }

    /* A press on a part: the joystick targets are the pointer's; the card's
     * button is held; RESET fires on the click. */
    void press(int idx)
    {
        const zx_control &c = m_layout[idx];
        if (c.target < ZX_TARGET_SYSACT(0)) {
            zxsession_pointer_press(m_session, c.target, 1);
        } else if (c.kind == ZX_CTL_CARD_BUTTON && cardMode() >= 0) {
            zxsession_card_button(m_session, 1);
        }
    }

    void release(int idx, bool click)
    {
        const zx_control &c = m_layout[idx];
        if (c.target < ZX_TARGET_SYSACT(0)) {
            zxsession_pointer_press(m_session, c.target, 0);
            return;
        }
        const int sa = c.target - ZX_TARGET_SYSACT(0);
        if (c.kind == ZX_CTL_CARD_BUTTON) {
            if (cardMode() >= 0) zxsession_card_button(m_session, 0);
        } else if (click) {
            if (c.kind == ZX_CTL_MODE_SWITCH && cardMode() < 0) return;
            /* the main window runs these: it refreshes what a power cycle
             * changes (RESET the session does itself) */
            if (sa == ZX_SYSACT_RESET) zxsession_reset(m_session);
            else zxsession_sysaction_post(m_session, sa);
        }
    }

    /* A drag on the stick: the directions its vector from the middle holds. */
    void setStick(const QPointF &pos)
    {
        const QRectF r = rectOf(m_stickIdx);
        const QPointF d = pos - r.center();
        const unsigned mask = zxsession_stick_from_vector(float(d.x()), float(d.y()), float(r.width() / 2));
        if (mask == m_stickMask) return;
        m_stickMask = mask;
        zxsession_pointer_joy(m_session, m_dragPort, mask);
        update();
    }

    /* Map mode: a click on a part picks its target. */
    void pick(const QPointF &pos)
    {
        for (int sa = 0; sa < ZX_SYSACT_COUNT; ++sa)
            if (actionRect(sa).contains(pos)) {
                m_onPick(ZX_TARGET_SYSACT(sa));
                return;
            }
        const int idx = hitAt(pos);
        if (idx < 0) return;
        const zx_control &c = m_layout[idx];
        if (c.target >= 0)
            m_onPick(c.target);
        else if (c.kind == ZX_CTL_STICK)
            m_onHint(QStringLiteral("Map the four arrows and FIRE: a diagonal holds two of them."));
    }

    QString tipAt(const QPoint &pos) const
    {
        for (int sa = 0; sa < ZX_SYSACT_COUNT; ++sa)
            if (showActions() && actionRect(sa).contains(pos)) return bindingTip(m_session, ZX_TARGET_SYSACT(sa));
        const int idx = hitAt(pos);
        if (idx < 0) return QString();
        const zx_control &c = m_layout[idx];
        switch (c.kind) {
        case ZX_CTL_STICK: return QStringLiteral("Drag from the middle to tilt: eight directions");
        case ZX_CTL_MODE_SWITCH: return QStringLiteral("Click to switch the card between FujiNet and SpectraNet (power-cycles)");
        case ZX_CTL_CARD_BUTTON: return QStringLiteral("The card's button: press for its NMI menu; hold 2 seconds to leave SpectraNet");
        case ZX_CTL_BUTTON: return QStringLiteral("%1 (%2)").arg(local(c.label), bindingTip(m_session, c.target));
        default: break;
        }
        if (c.target >= 0) return bindingTip(m_session, c.target);
        return QString();
    }

    bool mapping() const { return m_map != -2; }
    bool showBind() const { return mapping() || m_showBindings; }
    bool showActions() const { return showBind(); }

    /* the app's own actions, along the bottom (Map mode and "show bindings") */
    QRectF actionRect(int sa) const
    {
        const qreal gap = 6;
        const qreal w = (width() - 2 * kPadX - (ZX_SYSACT_COUNT - 1) * gap) / ZX_SYSACT_COUNT, h = 28;
        return QRectF(kPadX + sa * (w + gap), height() - kBottom + 8, w, h);
    }

    /* held now, or the part Map is waiting for a binding for */
    bool lit(int i) const
    {
        const zx_control &c = m_layout[i];
        if (mapping()) return c.target >= 0 && c.target == m_map;
        if (m_hold == Part && m_holdIdx == i && m_holdTarget >= 0) return true;
        return m_lit[(size_t)i] != 0;
    }

    /* ---- painting ---- */

    void paintCase(QPainter &p, const QRectF &r, const QColor &body, const QColor &edge)
    {
        QLinearGradient g(r.topLeft(), r.bottomLeft());
        g.setColorAt(0, body.lighter(125));
        g.setColorAt(0.5, body);
        g.setColorAt(1, body.darker(125));
        p.setPen(QPen(edge, 2));
        p.setBrush(g);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 9, 9);
    }

    void paintBadge(QPainter &p, const QRectF &r, const QString &text, const QColor &ink)
    {
        QFont f = scaledFont(font(), 1.7, true);
        f.setItalic(true);
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        p.setPen(ink);
        /* left aligned in its rect, the font fitted to it */
        const QStringList lines{ text };
        QFontMetricsF fm(f);
        while (fm.horizontalAdvance(text) > r.width() && f.pointSizeF() > 6) {
            f.setPointSizeF(f.pointSizeF() - 0.5);
            fm = QFontMetricsF(f);
        }
        p.setFont(f);
        p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, text);
    }

    /* four parallel stripes at 45 degrees, rising to the right */
    void paintRainbow(QPainter &p, const QRectF &r)
    {
        const unsigned cols[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW, ZX_SKIN_RAINBOW_GREEN, ZX_SKIN_RAINBOW_CYAN };
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(r, 3, 3);
        p.setClipPath(clip);
        const qreal span = r.width() + r.height();
        const qreal d = span / 4;
        p.setPen(Qt::NoPen);
        for (int k = 0; k < 4; ++k) {
            /* the band u = (x - left) + (y - top) in [k d, (k + 1) d] */
            const qreal u0 = k * d, u1 = (k + 1) * d;
            QPolygonF poly;
            poly << QPointF(r.left() + u0, r.top()) << QPointF(r.left() + u1, r.top())
                 << QPointF(r.left(), r.top() + u1) << QPointF(r.left(), r.top() + u0);
            /* beyond the rect's own extent the band carries on down and right */
            QPolygonF full;
            full << QPointF(r.left() + u0, r.top()) << QPointF(r.left() + u1, r.top())
                 << QPointF(r.left() + u1 - r.height() * 1.2, r.top() + r.height() * 1.2)
                 << QPointF(r.left() + u0 - r.height() * 1.2, r.top() + r.height() * 1.2);
            p.setBrush(rgb(cols[k]));
            p.drawPolygon(full);
        }
        p.restore();
    }

    void paintGrille(QPainter &p, const QRectF &r, const QColor &body)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(body.darker(150));
        p.drawRoundedRect(r, 3, 3);
        const int ribs = 14;
        const qreal step = r.width() / ribs;
        p.setBrush(body.lighter(135));
        for (int k = 0; k < ribs; ++k)
            p.drawRect(QRectF(r.left() + k * step + step * 0.28, r.top() + 3, step * 0.44, r.height() - 6));
    }

    void paintTape(QPainter &p, const QRectF &r, const QColor &body)
    {
        p.setPen(QPen(body.darker(160), 1));
        p.setBrush(body.darker(120));
        p.drawRoundedRect(r, 3, 3);
        /* the cassette window with its two spools */
        const QRectF win(r.left() + r.width() * 0.08, r.top() + r.height() * 0.08, r.width() * 0.84, r.height() * 0.5);
        p.setBrush(QColor(0x1A, 0x1A, 0x1C));
        p.drawRoundedRect(win, 3, 3);
        const qreal sr = win.height() * 0.3;
        for (qreal cx : { win.left() + win.width() * 0.3, win.left() + win.width() * 0.7 }) {
            p.setPen(QPen(QColor(0xB8, 0xB8, 0xB4), 1.2));
            p.setBrush(QColor(0x44, 0x44, 0x46));
            p.drawEllipse(QPointF(cx, win.center().y()), sr, sr);
            p.setBrush(QColor(0xD0, 0xD0, 0xCC));
            p.drawEllipse(QPointF(cx, win.center().y()), sr * 0.35, sr * 0.35);
        }
        /* the piano keys */
        const int keys = 6;
        const qreal kw = r.width() * 0.84 / keys;
        p.setPen(QPen(body.darker(180), 1));
        p.setBrush(QColor(0xB4, 0xB6, 0xBA));
        for (int k = 0; k < keys; ++k)
            p.drawRect(QRectF(r.left() + r.width() * 0.08 + k * kw + 1, r.top() + r.height() * 0.66, kw - 2, r.height() * 0.26));
    }

    void paintDrive(QPainter &p, const QRectF &r, const QColor &body)
    {
        p.setPen(QPen(body.darker(160), 1));
        p.setBrush(body.darker(115));
        p.drawRoundedRect(r, 3, 3);
        /* the disk slot and the eject button, the lamp */
        p.setBrush(QColor(0x08, 0x08, 0x0A));
        p.drawRoundedRect(QRectF(r.left() + r.width() * 0.08, r.top() + r.height() * 0.2, r.width() * 0.84, r.height() * 0.14), 2, 2);
        p.setPen(QPen(body.darker(180), 1));
        p.setBrush(QColor(0x9A, 0x9C, 0xA0));
        p.drawRoundedRect(QRectF(r.left() + r.width() * 0.62, r.top() + r.height() * 0.52, r.width() * 0.3, r.height() * 0.2), 2, 2);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x3A, 0x0C, 0x0A));
        p.drawEllipse(QPointF(r.left() + r.width() * 0.16, r.top() + r.height() * 0.62), 3, 3);
    }

    void paintButton(QPainter &p, int idx, const QColor &body, const QColor &ink)
    {
        const zx_control &c = m_layout[idx];
        const bool held = lit(idx);
        QRectF r = rectOf(idx);
        if (held) r.translate(0, 1.5);
        const QColor face = held ? zxAccentColor() : body.lightness() < 90 ? QColor(0x4A, 0x4C, 0x52) : body.lighter(125);
        p.setPen(QPen(held ? zxAccentDarkColor() : face.darker(180), 1.2));
        p.setBrush(face);
        p.drawRoundedRect(r, 5, 5);
        p.setPen(held ? zxAccentInk() : (face.lightness() < 128 ? QColor(0xEE, 0xEE, 0xEE) : ink));
        const QString text = showBind() && c.target >= 0 ? bindingText(m_session, c.target) : local(c.label);
        drawFitted(p, r.adjusted(2, 1, -2, -1), text, scaledFont(font(), 0.66, true));
    }

    void paintCardButton(QPainter &p, int idx)
    {
        const zx_control &c = m_layout[idx];
        const bool held = lit(idx);
        const bool off = cardMode() < 0;
        const QRectF r = rectOf(idx);
        QRadialGradient g(r.center() - QPointF(r.width() * 0.15, r.height() * 0.2), r.width() * 0.7);
        g.setColorAt(0, held ? zxAccentColor().lighter(115) : QColor(0x6A, 0x6C, 0x72));
        g.setColorAt(1, held ? zxAccentColor() : QColor(0x2C, 0x2D, 0x31));
        p.setPen(QPen(held ? zxAccentDarkColor() : QColor(0x10, 0x10, 0x12), 1.5));
        p.setBrush(g);
        p.drawEllipse(held ? r.translated(0, 1) : r);
        p.setPen(held ? zxAccentInk() : (off ? QColor(0x80, 0x80, 0x80) : QColor(0xEE, 0xEE, 0xEE)));
        const QString text = showBind() && c.target >= 0 ? bindingText(m_session, c.target) : QStringLiteral("NMI");
        drawFitted(p, r.adjusted(3, 3, -3, -3), text, scaledFont(font(), 0.7, true));
    }

    /* a two-position slide switch: FujiNet | SpectraNet, the knob on the card's mode */
    void paintSwitch(QPainter &p, int idx)
    {
        const zx_control &c = m_layout[idx];
        const bool held = lit(idx);
        const int mode = cardMode();
        const QRectF r = rectOf(idx);
        p.setPen(QPen(QColor(0x08, 0x08, 0x0A), 1.2));
        p.setBrush(QColor(0x1E, 0x1F, 0x23));
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        if (showBind() && c.target >= 0) {
            p.setPen(QColor(0xDD, 0xDD, 0xDD));
            drawFitted(p, r.adjusted(6, 1, -6, -1), bindingText(m_session, c.target).replace(QLatin1Char('\n'), QStringLiteral(" · ")),
                       scaledFont(font(), 0.66, true));
            return;
        }
        const qreal half = r.width() / 2;
        const QRectF left(r.left(), r.top(), half, r.height()), right(r.left() + half, r.top(), half, r.height());
        if (mode >= 0) {
            const QRectF knob = (mode == ZX_CARD_SPECTRANET ? right : left).adjusted(2, 2, -2, -2);
            p.setPen(QPen(held ? zxAccentDarkColor() : QColor(0x7A, 0x7C, 0x82), 1));
            p.setBrush(zxAccentColor());
            p.drawRoundedRect(knob, knob.height() / 2, knob.height() / 2);
        }
        const QFont f = scaledFont(font(), 0.66, true);
        p.setPen(mode == ZX_CARD_FUJINET ? zxAccentInk() : (mode < 0 ? QColor(0x70, 0x70, 0x70) : QColor(0xD0, 0xD0, 0xD0)));
        drawFitted(p, left.adjusted(4, 0, -2, 0), QStringLiteral("FujiNet"), f);
        p.setPen(mode == ZX_CARD_SPECTRANET ? zxAccentInk() : (mode < 0 ? QColor(0x70, 0x70, 0x70) : QColor(0xD0, 0xD0, 0xD0)));
        drawFitted(p, right.adjusted(2, 0, -4, 0), QStringLiteral("SpectraNet"), f);
    }

    void paintSocket(QPainter &p, const QRectF &r, const QString &text)
    {
        p.setPen(QPen(QColor(0x08, 0x08, 0x0A), 1));
        p.setBrush(QColor(0x2A, 0x2B, 0x30));
        p.drawRoundedRect(r, 4, 4);
        p.setPen(QColor(0xE4, 0xE4, 0xE6));
        QFont f = scaledFont(font(), 0.8, true);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
        drawFitted(p, r.adjusted(8, 0, -8, 0), text, f);
    }

    /* the width of port's base: the unit its parts are fractions of */
    qreal baseWidth(int port) const
    {
        for (int i = 0; i < m_n; ++i)
            if (m_layout[i].kind == ZX_CTL_JOY_BASE && m_layout[i].port == port) return rectOf(i).width();
        return 200;
    }

    void paintBase(QPainter &p, const QRectF &r)
    {
        const qreal rad = 0.11 * r.width();
        QLinearGradient g(r.topLeft(), r.bottomLeft());
        g.setColorAt(0, rgb(ZX_SKIN_STICK_BASE_RGB).lighter(180));
        g.setColorAt(0.12, rgb(ZX_SKIN_STICK_BASE_RGB).lighter(120));
        g.setColorAt(1, rgb(ZX_SKIN_STICK_BASE_RGB));
        p.setPen(QPen(rgb(ZX_SKIN_STICK_RIM_RGB), 2));
        p.setBrush(g);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), rad, rad);
    }

    void paintStick(QPainter &p, int idx)
    {
        const zx_control &c = m_layout[idx];
        const QRectF r = rectOf(idx);
        const qreal bw = baseWidth(c.port);
        /* the raised top plate with its drop edge */
        p.setPen(Qt::NoPen);
        p.setBrush(rgb(ZX_SKIN_STICK_EDGE_RGB));
        p.drawRoundedRect(r.translated(0, 2.5), 0.02 * bw, 0.02 * bw);
        p.setPen(QPen(rgb(ZX_SKIN_STICK_RIM_RGB), 1));
        p.setBrush(rgb(ZX_SKIN_STICK_TOP_RGB));
        p.drawRoundedRect(r, 0.02 * bw, 0.02 * bw);
        /* the dome at its centre */
        const QPointF mid = r.center();
        p.setPen(QPen(rgb(ZX_SKIN_STICK_EDGE_RGB), 1));
        p.setBrush(rgb(ZX_SKIN_STICK_DOME_RGB));
        p.drawEllipse(mid, ZX_STICK_DOME_R * bw, ZX_STICK_DOME_R * bw);
        /* the ball moves toward what is held: the mouse, or any pad or key */
        unsigned m = m_hold == Stick && m_dragPort == c.port ? m_stickMask : 0;
        for (int d = 0; d < ZX_JOY_FIRE; ++d)
            if (zxsession_target_held(m_session, ZX_TARGET_JOY(c.port, d))) m |= 1u << d;
        QPointF dir;
        if (m & (1u << ZX_JOY_LEFT)) dir.rx() -= 1;
        if (m & (1u << ZX_JOY_RIGHT)) dir.rx() += 1;
        if (m & (1u << ZX_JOY_UP)) dir.ry() -= 1;
        if (m & (1u << ZX_JOY_DOWN)) dir.ry() += 1;
        const qreal len = std::hypot(dir.x(), dir.y());
        if (len > 0) dir /= len;
        const QPointF ball = mid + QPointF(0, -ZX_STICK_BALL_DY * bw) + dir * (ZX_STICK_TRAVEL * bw);
        const qreal br = ZX_STICK_BALL_R * bw;
        /* the chrome shaft from the dome to the ball */
        p.setPen(QPen(rgb(ZX_SKIN_STICK_SHAFT_RGB), 0.035 * bw, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(mid, ball);
        QRadialGradient bg(ball - QPointF(br * 0.35, br * 0.4), br * 1.5);
        bg.setColorAt(0, rgb(ZX_SKIN_STICK_HILITE_RGB).lighter(130));
        bg.setColorAt(0.45, rgb(ZX_SKIN_STICK_BALL_RGB));
        bg.setColorAt(1, rgb(ZX_SKIN_STICK_BALL_RGB).darker(220));
        p.setPen(QPen(rgb(ZX_SKIN_STICK_BALL_RGB).darker(300), 1));
        p.setBrush(bg);
        p.drawEllipse(ball, br, br);
    }

    void paintArrow(QPainter &p, int idx)
    {
        const zx_control &c = m_layout[idx];
        const bool held = lit(idx);
        const QRectF r = rectOf(idx);
        if (showBind() && c.target >= 0) {
            p.setPen(QPen(held ? zxAccentDarkColor() : QColor(0x03, 0x03, 0x05), 1));
            p.setBrush(held ? zxAccentColor() : QColor(0x2A, 0x2A, 0x30));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(held ? zxAccentInk() : QColor(0xDD, 0xDD, 0xDD));
            drawFitted(p, r.adjusted(1, 1, -1, -1), bindingText(m_session, c.target), scaledFont(font(), 0.55, true));
            return;
        }
        const QPointF m = r.center();
        const qreal a = qMin(r.width(), r.height()) * 0.5;
        QPolygonF tri;
        if (c.act_mask & (1u << ZX_JOY_UP)) tri << QPointF(m.x(), m.y() - a) << QPointF(m.x() - a, m.y() + a * 0.8) << QPointF(m.x() + a, m.y() + a * 0.8);
        else if (c.act_mask & (1u << ZX_JOY_DOWN)) tri << QPointF(m.x(), m.y() + a) << QPointF(m.x() - a, m.y() - a * 0.8) << QPointF(m.x() + a, m.y() - a * 0.8);
        else if (c.act_mask & (1u << ZX_JOY_LEFT)) tri << QPointF(m.x() - a, m.y()) << QPointF(m.x() + a * 0.8, m.y() - a) << QPointF(m.x() + a * 0.8, m.y() + a);
        else tri << QPointF(m.x() + a, m.y()) << QPointF(m.x() - a * 0.8, m.y() - a) << QPointF(m.x() - a * 0.8, m.y() + a);
        p.setPen(held ? QPen(zxAccentDarkColor(), 1) : Qt::NoPen);
        p.setBrush(held ? zxAccentColor() : QColor(0x78, 0x7A, 0x82));
        p.drawPolygon(tri);
    }

    void paintFire(QPainter &p, int idx)
    {
        const zx_control &c = m_layout[idx];
        const bool held = lit(idx);
        const QRectF r = rectOf(idx);
        /* the black barrel, the red ring, the cap (darker while pressed) */
        p.setPen(Qt::NoPen);
        p.setBrush(rgb(ZX_SKIN_FIRE_BARREL_RGB));
        p.drawEllipse(r);
        const QPointF m = r.center();
        const qreal R = r.width() / 2;
        p.setBrush(rgb(ZX_SKIN_FIRE_RING_RGB));
        p.drawEllipse(m, R * 0.78, R * 0.78);
        QRadialGradient g(m - QPointF(R * 0.2, R * 0.25), R * 0.7);
        const QColor cap = rgb(held ? ZX_SKIN_FIRE_DOWN_RGB : ZX_SKIN_FIRE_CAP_RGB);
        g.setColorAt(0, held ? cap : cap.lighter(125));
        g.setColorAt(1, cap);
        p.setBrush(g);
        p.drawEllipse(m, R * 0.59, R * 0.59);
        if (held) {
            p.setPen(QPen(zxAccentColor(), 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(m, R * 0.86, R * 0.86);
        }
        if (showBind() && c.target >= 0) {
            p.setPen(QColor(Qt::white));
            drawFitted(p, r.adjusted(r.width() * 0.2, r.height() * 0.2, -r.width() * 0.2, -r.height() * 0.2),
                       bindingText(m_session, c.target), scaledFont(font(), 0.65, true));
        }
    }

    /* the app's own actions, along the bottom, while Map mode shows bindings */
    void paintActions(QPainter &p)
    {
        if (!showActions()) return;
        for (int sa = 0; sa < ZX_SYSACT_COUNT; ++sa) {
            const int target = ZX_TARGET_SYSACT(sa);
            const bool on = mapping() && m_map == target;
            const QRectF r = actionRect(sa);
            p.setPen(QPen(on ? zxAccentDarkColor() : kPlateEdge, on ? 1.5 : 1));
            p.setBrush(on ? zxAccentColor() : kPlate);
            p.drawRoundedRect(r, 8, 8);
            p.setPen(on ? zxAccentInk() : kInk);
            QString text = local(zx_target_short_name(target));
            const QString b = bindingText(m_session, target).replace(QLatin1Char('\n'), QStringLiteral(" · "));
            drawFitted(p, r.adjusted(4, 0, -4, 0), text + QStringLiteral("\n") + b, scaledFont(font(), 0.66, true));
        }
    }

    zxsession *m_session;
    std::function<void(int)> m_onPick;
    std::function<void(const QString &)> m_onHint;
    const zx_control *m_layout = nullptr;
    int m_n = 0;
    float m_layoutH = 0;
    std::vector<char> m_lit;
    QComboBox *m_joyBox[ZX_PLAYERS] = {};
    int m_cardShown = -2;
    int m_machineShown = -1;
    bool m_showBindings = false;
    int m_map = -2;
    Hold m_hold = None;
    int m_holdIdx = -1;          /* the part the mouse holds */
    int m_holdTarget = -1;       /* ... and its target, while it is down on it */
    int m_dragPort = -1;         /* the stick the mouse began on */
    int m_stickIdx = -1;
    unsigned m_stickMask = 0;
};

/* ---- ControllersWindow --------------------------------------------------------------- */

class ControllersWindow : public QWidget {
public:
    ControllersWindow(zxsession *session, QWidget *parent);
    void present();
    void refresh();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void changeEvent(QEvent *e) override;
    /* Tab is a key of the console's, not focus traversal. */
    bool focusNextPrevChild(bool) override { return false; }

private:
    void letGo();
    void setMapState(int state);
    void bound(int target, const QString &what, const char *stolen);
    void pollCapture();
    void pollHeld();
    void pollSlow();
    void rebuildPads();
    void refreshPadPorts();

    zxsession *m_session;
    SkinWidget *m_console = nullptr;
    QWidget *m_padArea = nullptr;
    QVBoxLayout *m_padBox = nullptr;
    std::vector<QWidget *> m_padRows;
    std::vector<QLabel *> m_padEff;       /* each pad's "drives joystick N" */
    unsigned m_padGen = ~0u;
    QPushButton *m_mapButton = nullptr;
    ElidedLabel *m_hint = nullptr;
    QTimer m_captureTimer;
    QTimer m_heldTimer;
    QTimer m_slowTimer;
    uint32_t m_swallow = 0;               /* the key Map took: its repeats and release too */
    /* -2 idle, -1 armed and waiting for a target, >= 0 waiting for a key or
     * gamepad button for that target. */
    int m_mapState = -2;
};

ControllersWindow::ControllersWindow(zxsession *session, QWidget *parent)
    /* A dialog-type window, so a tiling compositor floats it: it is a panel
     * of fixed-size parts and nothing here wants more room. */
    : QWidget(parent, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint),
      m_session(session)
{
    setObjectName(QStringLiteral("controllers"));
    setWindowTitle(QStringLiteral("Controllers"));
    setProperty("zxHelpContext", QStringLiteral("controllers"));
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    /* Sized to its parts and kept there: a resizable panel gets tiled and its
     * parts stretched. */
    root->setSizeConstraint(QLayout::SetFixedSize);

    m_console = new SkinWidget(
        session,
        [this](int target) { setMapState(target); },
        [this](const QString &text) { m_hint->setText(text); });
    root->addWidget(m_console, 0, Qt::AlignHCenter);

    /* Gamepads: one row per pad, rebuilt as they come and go, in room for a
     * fixed number so the window does not change size when one is plugged in */
    auto *pads = new QGroupBox(QStringLiteral("Gamepads"));
    auto *gv = new QVBoxLayout(pads);
    m_padArea = new QWidget;
    m_padBox = new QVBoxLayout(m_padArea);
    m_padBox->setContentsMargins(0, 0, 0, 0);
    m_padBox->setSpacing(2);
    const int rowH = QComboBox().sizeHint().height() + 2;
    m_padArea->setFixedHeight(rowH * kMaxPadRows + m_padBox->spacing() * (kMaxPadRows - 1));
    m_padBox->setAlignment(Qt::AlignTop);
    gv->addWidget(m_padArea);
    root->addWidget(pads);

    auto *maprow = new QHBoxLayout;
    m_mapButton = new QPushButton(QStringLiteral("Map"));
    m_mapButton->setFocusPolicy(Qt::NoFocus);
    m_mapButton->setFixedWidth(qMax(m_mapButton->sizeHint().width(),
                                    m_mapButton->fontMetrics().horizontalAdvance(QStringLiteral("Done")) + 32));
    m_mapButton->setToolTip(QStringLiteral("Pick a part, then press a key or a gamepad button to give it"));
    connect(m_mapButton, &QPushButton::clicked, this, [this] { setMapState(m_mapState == -2 ? -1 : -2); });
    auto *defaults = new QPushButton(QStringLiteral("Defaults"));
    defaults->setFocusPolicy(Qt::NoFocus);
    defaults->setToolTip(QStringLiteral("Put every key and gamepad button back to its default"));
    connect(defaults, &QPushButton::clicked, this, [this] {
        zxsession_bindings_reset(m_session);
        setMapState(m_mapState == -2 ? -2 : -1);
        m_hint->setText(QStringLiteral("Every control is back to its default."));
    });
    auto *bindings = new QCheckBox(QStringLiteral("Show bindings"));
    bindings->setFocusPolicy(Qt::NoFocus);
    bindings->setToolTip(QStringLiteral("Show the key and gamepad button each part has"));
    /* "controllers_show_bindings"; the older spellings are read when it is absent */
    int savedBindings = zxsession_get_int(session, "controllers_show_bindings", -1);
    if (savedBindings < 0) savedBindings = zxsession_get_int(session, "controllers_bindings", -1);
    if (savedBindings < 0) savedBindings = zxsession_get_int(session, "controllers_key_names", -1);
    if (savedBindings < 0) savedBindings = zxsession_get_int(session, "show_bindings", -1);
    bindings->setChecked(savedBindings > 0);
    connect(bindings, &QCheckBox::toggled, this, [this](bool on) {
        zxsession_set_int(m_session, "controllers_show_bindings", on ? 1 : 0);
        m_console->setShowBindings(on);
    });
    m_console->setShowBindings(bindings->isChecked());
    maprow->addWidget(m_mapButton);
    maprow->addWidget(defaults);
    maprow->addWidget(bindings);
    maprow->addStretch(1);
    QAbstractButton *help = zxHelpButton(QStringLiteral("controllers"));
    maprow->addWidget(help);
    root->addLayout(maprow);
    m_hint = new ElidedLabel(true, 2);
    root->addWidget(m_hint);

    connect(&m_captureTimer, &QTimer::timeout, this, [this] { pollCapture(); });
    connect(&m_heldTimer, &QTimer::timeout, this, [this] { pollHeld(); });
    connect(&m_slowTimer, &QTimer::timeout, this, [this] { pollSlow(); });
    setMapState(-2);
    letGo();
    pollHeld();
}

/* Lets go of what the mouse holds in this window. */
void ControllersWindow::letGo()
{
    m_console->releaseAll();
}

/* ---- Map mode -------------------------------------------------------------------------- */

void ControllersWindow::setMapState(int state)
{
    m_mapState = state;
    if (state == -2) {
        m_captureTimer.stop();
        zxsession_gamepad_capture_cancel(m_session);
        m_mapButton->setText(QStringLiteral("Map"));
        m_mapButton->setStyleSheet(QString());
        m_hint->setText(QStringLiteral("Press a key with the mouse to hold it; drag from a stick's middle to tilt "
                                       "it. Typing here goes to the Spectrum as in the main window."));
    } else if (state == -1) {
        m_captureTimer.stop();
        zxsession_gamepad_capture_cancel(m_session);
        m_mapButton->setText(QStringLiteral("Done"));
        m_mapButton->setStyleSheet(zxAccentFill());
        m_hint->setText(QStringLiteral("Click a part to remap it. Escape leaves Map."));
    } else {
        letGo();
        m_hint->setText(QStringLiteral("Press a key or a gamepad button for %1 (Escape cancels).")
                            .arg(local(zx_target_name(state))));
        zxsession_gamepad_capture_begin(m_session);
        m_captureTimer.start(50);
    }
    m_console->setMap(m_mapState);
    pollHeld();
}

/* A binding was made: stay armed, since remapping several in a row is normal. */
void ControllersWindow::bound(int target, const QString &what, const char *stolen)
{
    setMapState(-1);
    m_hint->setText(stolen[0] ? QStringLiteral("%1 is now %2 (taken from %3)").arg(local(zx_target_name(target)), what, local(stolen))
                              : QStringLiteral("%1 is now %2").arg(local(zx_target_name(target)), what));
}

void ControllersWindow::pollCapture()
{
    int button;
    if (m_mapState < 0) { m_captureTimer.stop(); return; }
    if (!zxsession_gamepad_capture_poll(m_session, &button)) return;
    char stolen[128] = "";
    const int target = m_mapState;
    zxsession_binding_set_button(m_session, target, button, stolen, sizeof stolen);
    bound(target, local(zx_pad_button_name(button)), stolen);
}

/* ---- polling ---------------------------------------------------------------------------- */

/* What the console sees held, from every source, lit (25 Hz while visible). */
void ControllersWindow::pollHeld()
{
    m_console->pollHeld();
}

/* Hot-plugged pads and auto-assignment changes. */
void ControllersWindow::pollSlow()
{
    const unsigned gen = zxsession_gamepad_generation(m_session);
    if (gen != m_padGen) {
        m_padGen = gen;
        rebuildPads();
    } else {
        refreshPadPorts();
    }
}

/* ---- gamepads --------------------------------------------------------------------------- */

void ControllersWindow::refreshPadPorts()
{
    for (int i = 0; i < (int)m_padEff.size(); ++i) {
        const int eff = zxsession_gamepad_effective_port(m_session, i);
        const QString text = eff >= 0 ? QStringLiteral("drives joystick %1").arg(eff + 1) : QStringLiteral("drives nothing");
        if (m_padEff[(size_t)i]->text() != text) m_padEff[(size_t)i]->setText(text);
    }
}

/* One row per pad: its name, the joystick it drives and the one it is set to. */
void ControllersWindow::rebuildPads()
{
    for (QWidget *w : m_padRows) delete w;
    m_padRows.clear();
    m_padEff.clear();
    const int n = zxsession_gamepad_count(m_session);
    if (n == 0) {
        auto *none = new QLabel(QStringLiteral("No gamepads connected"));
        none->setStyleSheet(QStringLiteral("color: gray;"));
        m_padBox->addWidget(none);
        m_padRows.push_back(none);
        return;
    }
    for (int i = 0; i < n && i < kMaxPadRows; ++i) {
        char name[128];
        zxsession_gamepad_name(m_session, i, name, sizeof name);
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *label = new ElidedLabel(false);
        label->setText(local(name));
        label->setToolTip(local(name));
        auto *eff = new QLabel;
        eff->setStyleSheet(QStringLiteral("color: gray;"));
        /* -1 = automatic (connection order), 0-1 = that joystick */
        auto *box = new QComboBox;
        box->setFocusPolicy(Qt::NoFocus);
        box->addItems({ QStringLiteral("Automatic"), QStringLiteral("Joystick 1"), QStringLiteral("Joystick 2") });
        const int assign = zxsession_gamepad_assignment(m_session, i);
        box->setCurrentIndex(assign < 0 || assign > 1 ? 0 : assign + 1);
        connect(box, &QComboBox::currentIndexChanged, this, [this, i](int idx) {
            zxsession_gamepad_assign(m_session, i, idx <= 0 ? -1 : idx - 1);
            refreshPadPorts();
        });
        h->addWidget(label, 1);
        h->addWidget(eff);
        h->addWidget(box);
        m_padBox->addWidget(row);
        m_padRows.push_back(row);
        m_padEff.push_back(eff);
    }
    if (n > kMaxPadRows) {
        /* the rest are in Preferences ▸ Input */
        m_padEff.back()->setToolTip(QStringLiteral("%1 more gamepads are listed in Preferences").arg(n - kMaxPadRows));
    }
    refreshPadPorts();
}

/* ---- the window ------------------------------------------------------------------------- */

void ControllersWindow::present()
{
    m_padGen = zxsession_gamepad_generation(m_session);
    rebuildPads();
    show();
    raise();
}

void ControllersWindow::refresh()
{
    m_console->reload();
    if (isVisible()) {
        letGo();
        pollHeld();
    }
}

void ControllersWindow::showEvent(QShowEvent *e)
{
    pollHeld();
    m_heldTimer.start(20);
    m_slowTimer.start(250);
    QWidget::showEvent(e);
}

void ControllersWindow::hideEvent(QHideEvent *e)
{
    m_heldTimer.stop();
    m_slowTimer.stop();
    setMapState(-2);
    letGo();
    QWidget::hideEvent(e);
}

/* Only what this window holds: the main window releases its own keys. */
void ControllersWindow::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::ActivationChange && !isActiveWindow()) {
        letGo();
        zxsession_release_all(m_session);
        m_swallow = 0;
    }
    QWidget::changeEvent(e);
}

void ControllersWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F9) {
        if (!e->isAutoRepeat()) hide();
        return;
    }
    if (e->key() == Qt::Key_F10) {
        if (!e->isAutoRepeat()) zxKeyboardToggle(parentWidget(), m_session);
        return;
    }
    if (e->key() == Qt::Key_F12) {
        if (!e->isAutoRepeat()) DebuggerWindow::toggleFor(parentWidget(), m_session);
        return;
    }
    const uint32_t ks = zxKeysymFromQt(e);
    if (m_swallow && ks == m_swallow) return;

    if (m_mapState != -2) {
        if (e->isAutoRepeat()) return;
        /* Esc backs out one step: a pending target, then Map itself */
        if (e->key() == Qt::Key_Escape) {
            m_swallow = ks;
            setMapState(m_mapState >= 0 ? -1 : -2);
            return;
        }
        if (m_mapState < 0 || !ks) return;      /* armed, or nothing to bind: nothing is typed */
        if (zxIsAppKey(e)) {
            m_hint->setText(QStringLiteral("F9, F10, F11 and F12 are the app's and cannot be bound."));
            return;
        }
        char stolen[128] = "", name[48] = "";
        const int target = m_mapState;
        zxsession_binding_set_key(m_session, target, ks, stolen, sizeof stolen);
        zxsession_keysym_name(ks, name, sizeof name);
        m_swallow = ks;
        bound(target, local(name), stolen);
        return;
    }
    /* Otherwise what the main window does with it; a system action goes to
     * the main window's queue, as a gamepad's does. */
    if (!ks || zxIsAppKey(e)) { QWidget::keyPressEvent(e); return; }
    const int sa = zxsession_key_sysaction(m_session, ks);
    if (sa >= 0) {
        if (!e->isAutoRepeat()) zxsession_sysaction_post(m_session, sa);
        return;
    }
    if (!zxForwardKey(m_session, e, ks, true)) QWidget::keyPressEvent(e);
}

void ControllersWindow::keyReleaseEvent(QKeyEvent *e)
{
    if (e->isAutoRepeat()) return;
    const uint32_t ks = zxKeysymFromQt(e);
    if (m_swallow && ks == m_swallow) {
        m_swallow = 0;
        return;
    }
    if (m_mapState != -2 || !ks) return;
    if (!zxForwardKey(m_session, e, ks, false)) QWidget::keyReleaseEvent(e);
}

QPointer<ControllersWindow> g_window;

} // namespace

void zxControllersToggle(QWidget *parent, zxsession *session)
{
    if (!g_window) g_window = new ControllersWindow(session, parent);
    if (g_window->isVisible()) g_window->hide();
    else g_window->present();
}

bool zxControllersVisible()
{
    return g_window && g_window->isVisible();
}

void zxControllersRefresh()
{
    if (g_window) g_window->refresh();
}
