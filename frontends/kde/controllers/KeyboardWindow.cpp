/*
 * KeyboardWindow -- see KeyboardWindow.h.
 *
 * Drawn from the session's layout for the model's keyboard style
 * (zxsession_keyboard_layout, in units of one key pitch): the case colour
 * behind a plate, a badge strip, and every key with the legends the core
 * gives it -- the character top left, the K-mode keyword along the bottom,
 * the SYMBOL SHIFT symbol top right in red, and on the 48K's plate the
 * extended-mode word above the key and the extended + SYMBOL SHIFT word
 * below it. Every size is a fixed number of pixels per layout unit and text is
 * shrunk to fit, so the window never changes size by itself.
 *
 * A press holds the key (zxsession_keycap_press: both its targets, for the
 * Plus and Amstrad keys made of two Spectrum keys) while the mouse is down;
 * what the machine sees held, from any source, is lit in the accent. MAP:
 * Map, then a key, then a host key or gamepad button binds the key's target
 * (a key made of two Spectrum keys has none to bind).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "KeyboardWindow.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolTip>
#include <QHelpEvent>
#include <QVBoxLayout>
#include <QtMath>

#include <functional>
#include <utility>
#include <vector>

#include "../FujiNetWindows.h"
#include "../KeyForward.h"
#include "../debugger/DebuggerWindow.h"
#include "../help/HelpWindow.h"
#include "ControllersWindow.h"

namespace {

constexpr int kPad = 14;

QColor rgb(unsigned v) { return QColor((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff); }
QString local(const char *s) { return QString::fromUtf8(s ? s : ""); }

QFont withPixelSize(QFont f, qreal px, bool bold)
{
    f.setPixelSize(qMax(5, qRound(px)));
    f.setBold(bold);
    return f;
}

/* One line (or several) in r, the font shrunk until it fits. */
void drawFit(QPainter &p, const QRectF &r, const QString &text, QFont f, Qt::Alignment al)
{
    for (;;) {
        const QFontMetricsF fm(f);
        const QRectF b = fm.boundingRect(QRectF(0, 0, 10000, 10000), Qt::AlignLeft, text);
        if ((b.width() <= r.width() + 0.5 && b.height() <= r.height() + 0.5) || f.pixelSize() <= 5) break;
        f.setPixelSize(f.pixelSize() - 1);
    }
    p.setFont(f);
    p.drawText(r, al, text);
}

class ElidedLabel : public QWidget {
public:
    explicit ElidedLabel(int lines = 2) : m_lines(lines)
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
        p.setPen(QColor(Qt::gray));
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, m_text);
    }

private:
    QString m_text;
    int m_lines;
};

QString bindingText(zxsession *s, int target)
{
    const zx_binding b = zxsession_binding_get(s, target);
    char key[48] = "";
    if (b.keysym) zxsession_keysym_name(b.keysym, key, sizeof key);
    QString text = key[0] ? local(key) : QStringLiteral("—");
    if (b.button != ZX_PAD_BTN_NONE) text += QLatin1Char('\n') + local(zx_pad_button_name(b.button));
    return text;
}

/* ---- KeyboardSkin ---------------------------------------------------------------------- */

class KeyboardSkin : public QWidget {
public:
    KeyboardSkin(zxsession *session, std::function<void(int)> onPick, std::function<void(const QString &)> onHint)
        : m_session(session), m_onPick(std::move(onPick)), m_onHint(std::move(onHint))
    {
        setFocusPolicy(Qt::NoFocus);
        load();
    }

    void reload()
    {
        releaseAll();
        load();
        update();
    }

    void releaseAll()
    {
        if (m_holdIdx >= 0) zxsession_keycap_press(m_session, &m_caps[m_holdIdx], 0);
        m_holdIdx = -1;
        update();
    }

    void setMap(int state) { m_map = state; update(); }
    void setShowBindings(bool on) { m_showBindings = on; update(); }

    void pollHeld()
    {
        bool changed = false;
        for (int i = 0; i < m_n; ++i) {
            const char on = held(m_caps[i]);
            if (on != m_lit[(size_t)i]) {
                m_lit[(size_t)i] = on;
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
        uint32_t body, plate, key, edge, text;
        zx_keyboard_colours(m_style, &body, &plate, &key, &edge, &text);
        int np = 0;
        const zx_kbd_part *parts = zxsession_keyboard_parts(m_style, &np);
        for (int i = 0; i < np; ++i) {
            const zx_kbd_part &part = parts[i];
            const QRectF r = rectOf(part.x, part.y, part.w, part.h);
            if (part.kind == 0) {
                QLinearGradient g(r.topLeft(), r.bottomLeft());
                g.setColorAt(0, rgb(body).lighter(115));
                g.setColorAt(1, rgb(body).darker(115));
                p.setPen(QPen(rgb(body).darker(160), 2));
                p.setBrush(g);
                p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 0.3 * m_unit, 0.3 * m_unit);
                /* the plate, where the keys sit, when it is a colour of its own */
                if (plate != body) {
                    const QRectF pl = rectOf(part.x + 0.2f, m_plateTop, part.w - 0.4f, part.h - m_plateTop - 0.2f);
                    QLinearGradient pg(pl.topLeft(), pl.bottomLeft());
                    pg.setColorAt(0, rgb(plate).lighter(108));
                    pg.setColorAt(1, rgb(plate).darker(108));
                    p.setPen(QPen(rgb(plate).darker(150), 1));
                    p.setBrush(pg);
                    p.drawRoundedRect(pl, 0.12 * m_unit, 0.12 * m_unit);
                }
            } else if (part.kind == 3) {
                /* four parallelogram bands, clipped to the case, under the keys */
                const QRectF body0 = rectOf(parts[0].x, parts[0].y, parts[0].w, parts[0].h).adjusted(1, 1, -1, -1);
                QPainterPath clip;
                clip.addRoundedRect(body0, 0.3 * m_unit, 0.3 * m_unit);
                p.save();
                p.setClipPath(clip);
                const unsigned cols[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW, ZX_SKIN_RAINBOW_GREEN, ZX_SKIN_RAINBOW_CYAN };
                const qreal lean = part.lean * m_unit;
                p.setPen(Qt::NoPen);
                for (int k = 0; k < 4; ++k) {
                    const qreal x0 = r.left() + k * r.width() / 4, x1 = r.left() + (k + 1) * r.width() / 4;
                    QPolygonF poly;
                    poly << QPointF(x0, r.bottom()) << QPointF(x1, r.bottom()) << QPointF(x1 + lean, r.top())
                         << QPointF(x0 + lean, r.top());
                    p.setBrush(rgb(cols[k]));
                    p.drawPolygon(poly);
                }
                p.restore();
            } else if (part.kind == 1 || part.kind == 2) {
                p.setPen(rgb(text));
                QFont f = withPixelSize(font(), qMin(r.height() * 0.62, m_unit * 0.55), true);
                f.setItalic(true);
                drawFit(p, r.adjusted(4, 0, -4, 0), local(part.label), f, Qt::AlignLeft | Qt::AlignVCenter);
            }
        }
        for (int i = 0; i < m_n; ++i) paintKey(p, i, rgb(key), rgb(edge), rgb(text));
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        const int idx = hitAt(e->position());
        if (m_map != -2) {
            if (idx < 0) return;
            const zx_keycap &c = m_caps[idx];
            if (c.target >= 0 && c.target2 < 0) m_onPick(c.target);
            else m_onHint(QStringLiteral("That key is made of two Spectrum keys: map them one at a time."));
            return;
        }
        if (m_holdIdx >= 0 || idx < 0) return;
        m_hold = m_holdIdx = idx;
        zxsession_keycap_press(m_session, &m_caps[idx], 1);
        update();
    }

    /* dragging off a key lets it go, and back on holds it again */
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_hold < 0) return;
        const bool on = hitAt(e->position()) == m_hold;
        if (on && m_holdIdx < 0) {
            m_holdIdx = m_hold;
            zxsession_keycap_press(m_session, &m_caps[m_hold], 1);
        } else if (!on && m_holdIdx >= 0) {
            zxsession_keycap_press(m_session, &m_caps[m_holdIdx], 0);
            m_holdIdx = -1;
        }
        update();
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        m_hold = -1;
        releaseAll();
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ToolTip) {
            auto *he = static_cast<QHelpEvent *>(e);
            const int idx = hitAt(he->pos());
            if (idx < 0 || m_caps[idx].target < 0) {
                QToolTip::hideText();
            } else {
                QToolTip::showText(he->globalPos(),
                                   QStringLiteral("%1: %2").arg(local(zx_target_name(m_caps[idx].target)),
                                                                bindingText(m_session, m_caps[idx].target).replace(QLatin1Char('\n'), QStringLiteral(", "))),
                                   this);
            }
            return true;
        }
        return QWidget::event(e);
    }

private:
    void load()
    {
        m_style = zx_keyboard_style_for(zxsession_get_int(m_session, "machine", ZX_MACHINE_48K));
        float w = 0, h = 0;
        m_caps = zxsession_keyboard_layout(m_style, &m_n, &w, &h);
        m_unit = qMin(58.0, 900.0 / w);
        m_lit.assign((size_t)m_n, 0);
        /* where the plate begins: under the badge strip */
        int np = 0;
        const zx_kbd_part *parts = zxsession_keyboard_parts(m_style, &np);
        m_plateTop = 1.0f;
        for (int i = 0; i < np; ++i)
            if (parts[i].kind == 1) m_plateTop = parts[i].y + parts[i].h + 0.1f;
        setFixedSize(qCeil(w * m_unit) + 2 * kPad, qCeil(h * m_unit) + 2 * kPad);
        updateGeometry();
    }

    QRectF rectOf(float x, float y, float w, float h) const
    {
        return QRectF(kPad + x * m_unit, kPad + y * m_unit, w * m_unit, h * m_unit);
    }

    int hitAt(const QPointF &pos) const
    {
        return zxsession_keyboard_hit(m_style, float((pos.x() - kPad) / m_unit), float((pos.y() - kPad) / m_unit));
    }

    /* held by anything: a key made of two Spectrum keys is lit when both are */
    bool held(const zx_keycap &c) const
    {
        if (c.target < 0) return false;
        if (!zxsession_target_held(m_session, c.target)) return false;
        return c.target2 < 0 || zxsession_target_held(m_session, c.target2) != 0;
    }

    bool lit(int i) const
    {
        const zx_keycap &c = m_caps[i];
        if (m_map != -2) return c.target >= 0 && c.target2 < 0 && c.target == m_map;
        const bool j = c.join >= 0 && c.join < m_n;
        return m_lit[(size_t)i] != 0 || m_holdIdx == i || (j && (m_lit[(size_t)c.join] != 0 || m_holdIdx == c.join));
    }

    /* a legend in its ink: the chip inks sit on a small chip of the other colour */
    void legend(QPainter &p, const QRectF &r, const char *text, int ink, qreal px, bool bold, Qt::Alignment al,
                const QColor &override = QColor())
    {
        if (!text || !text[0]) return;
        const QString t = local(text);
        const QColor col = override.isValid() ? override : rgb(zx_ink_rgb(m_style, ink));
        QFont f = withPixelSize(font(), px, bold);
        if (ink == ZX_INK_WHITE_ON_BLACK || ink == ZX_INK_BLACK_ON_WHITE) {
            const QFontMetricsF fm(f);
            const qreal w = qMin(r.width(), fm.horizontalAdvance(t) + 6);
            QRectF chip(r.center().x() - w / 2, r.top(), w, r.height());
            p.setPen(Qt::NoPen);
            p.setBrush(ink == ZX_INK_WHITE_ON_BLACK ? QColor(0, 0, 0) : QColor(255, 255, 255));
            p.drawRoundedRect(chip, 2, 2);
            p.setPen(col);
            drawFit(p, chip.adjusted(2, 0, -2, 0), t, f, Qt::AlignCenter);
            return;
        }
        p.setPen(col);
        drawFit(p, r, t, f, al);
    }

    void paintBlock(QPainter &p, const QRectF &r, int block, const QColor &ink)
    {
        p.setPen(QPen(ink, 0.8));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        const qreal hw = r.width() / 2, hh = r.height() / 2;
        if (block & ZX_BLOCK_TL) p.drawRect(QRectF(r.left(), r.top(), hw, hh));
        if (block & ZX_BLOCK_TR) p.drawRect(QRectF(r.left() + hw, r.top(), hw, hh));
        if (block & ZX_BLOCK_BL) p.drawRect(QRectF(r.left(), r.top() + hh, hw, hh));
        if (block & ZX_BLOCK_BR) p.drawRect(QRectF(r.left() + hw, r.top() + hh, hw, hh));
    }

    void paintKey(QPainter &p, int i, const QColor &key, const QColor &edge, const QColor &keyText)
    {
        const zx_keycap &c = m_caps[i];
        const bool on = lit(i);
        QRectF r = rectOf(c.x, c.y, c.w, c.h);
        if (on) r.translate(0, 1.5);
        const bool joined = c.join >= 0 && c.join < m_n;
        const qreal bandH = m_unit * 0.17;

        /* the plate's own legends, above and below an unstacked key */
        if (!c.stacked) {
            const qreal wide = m_unit * 0.1;
            qreal top = r.top() - 1;
            if (c.above && c.above[0]) {
                legend(p, QRectF(r.left() - wide / 2, top - bandH, r.width() + wide, bandH), c.above, c.above_ink,
                       bandH * 0.9, true, Qt::AlignCenter);
                top -= bandH;
            }
            if (c.colour && c.colour[0])
                legend(p, QRectF(r.left() - wide / 2, top - bandH, r.width() + wide, bandH), c.colour, c.colour_ink,
                       bandH * 0.9, true, Qt::AlignCenter);
            if (c.below && c.below[0])
                legend(p, QRectF(r.left() - wide / 2, r.bottom() + 1, r.width() + wide, bandH * 1.2), c.below, c.below_ink,
                       bandH * 1.0, true, Qt::AlignCenter);
        }

        /* the key */
        const qreal rad = qMin(r.width(), r.height()) * 0.16;
        const QColor face = on ? zxAccentColor() : key;
        QPainterPath shape;
        shape.addRoundedRect(r, rad, rad);
        if (joined) {
            QRectF o = rectOf(m_caps[c.join].x, m_caps[c.join].y, m_caps[c.join].w, m_caps[c.join].h);
            if (on) o.translate(0, 1.5);
            QPainterPath other;
            other.addRoundedRect(o, rad, rad);
            shape = shape.united(other);
            /* the seam: the upper half's width carried down over the lower's top */
            const QRectF &up = r.top() <= o.top() ? r : o;
            const QRectF &low = r.top() <= o.top() ? o : r;
            shape.addRect(QRectF(up.left(), up.bottom() - 2 * rad, up.width(), (low.top() - up.bottom()) + 4 * rad));
        }
        p.setPen(QPen(on ? zxAccentDarkColor() : edge, 1.4));
        p.setBrush(face);
        if (joined) {
            /* both halves drawn as one: the outline of the union only */
            p.drawPath(shape.simplified());
        } else {
            p.drawRoundedRect(r, rad, rad);
        }
        if (!on && !joined) {
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0, QColor(255, 255, 255, 38));
            g.setColorAt(1, QColor(255, 255, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawRoundedRect(r.adjusted(2, 2, -2, -r.height() * 0.45), rad, rad);
        }
        const QColor ink = on ? zxAccentInk() : keyText;
        const bool bind = (m_showBindings || m_map != -2) && c.target >= 0 && c.target2 < 0;
        if (bind) {
            p.setPen(ink);
            drawFit(p, r.adjusted(2, 1, -2, -1), bindingText(m_session, c.target),
                    withPixelSize(font(), r.height() * 0.32, true), Qt::AlignCenter);
            return;
        }
        const qreal h = r.height();
        const QColor onInk = on ? zxAccentInk() : QColor();

        if (c.stacked) {
            /* colour, above, below on the base; keyword, symbol, main in the dish */
            const qreal lh = h * 0.13;
            qreal y = r.top() + 2;
            for (auto line : { std::make_pair(c.colour, c.colour_ink), std::make_pair(c.above, c.above_ink),
                               std::make_pair(c.below, c.below_ink) }) {
                if (line.first && line.first[0]) {
                    legend(p, QRectF(r.left() + 2, y, r.width() - 4, lh), line.first, line.second, lh * 0.95, true,
                           Qt::AlignCenter, onInk);
                    y += lh;
                }
            }
            const QRectF dish(r.left() + r.width() * 0.07, r.top() + h * 0.4, r.width() * 0.86, h * 0.56);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? zxAccentDarkColor() : face.darker(150));
            p.drawRoundedRect(dish, rad, rad);
            legend(p, QRectF(dish.left() + 2, dish.top() + 1, dish.width() * 0.6, dish.height() * 0.3), c.keyword, ZX_INK_TEXT,
                   dish.height() * 0.24, false, Qt::AlignLeft | Qt::AlignVCenter, on ? zxAccentInk() : QColor());
            legend(p, QRectF(dish.left() + dish.width() * 0.5, dish.top() + 1, dish.width() * 0.48, dish.height() * 0.4), c.symbol,
                   c.symbol_ink, dish.height() * 0.3, true, Qt::AlignRight | Qt::AlignVCenter, onInk);
            if (c.main && c.main[0]) {
                const QString mt = local(c.main);
                legend(p, QRectF(dish.left() + 2, dish.top() + dish.height() * 0.38, dish.width() - 4, dish.height() * 0.6), c.main,
                       c.main_ink, dish.height() * (mt.size() > 2 || mt.contains(QLatin1Char('\n')) ? 0.3 : 0.5), true,
                       Qt::AlignCenter, onInk);
            }
        } else {
            if (c.main && c.main[0]) {
                const QString mt = local(c.main);
                const bool word = mt.size() > 2 || mt.contains(QLatin1Char('\n'));
                const QRectF mr(r.left() + 3, r.top() + 1, r.width() * (c.symbol && c.symbol[0] ? 0.62 : 0.92),
                                h * (word ? 0.55 : 0.55));
                legend(p, mr, c.main, c.main_ink, h * (mt.contains(QLatin1Char('\n')) ? 0.22 : word ? 0.27 : 0.4), true,
                       word ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignLeft | Qt::AlignTop, onInk.isValid() ? onInk : (c.main_ink == ZX_INK_TEXT ? keyText : QColor()));
            }
            legend(p, QRectF(r.left() + r.width() * 0.45, r.top() + 1, r.width() * 0.52, h * 0.42), c.symbol, c.symbol_ink,
                   h * 0.3, true, Qt::AlignRight | Qt::AlignTop, onInk.isValid() ? onInk : (c.symbol_ink == ZX_INK_TEXT ? keyText : QColor()));
            legend(p, QRectF(r.left() + 2, r.bottom() - h * 0.34, r.width() - 4, h * 0.3), c.keyword, ZX_INK_TEXT, h * 0.2, false,
                   Qt::AlignCenter, onInk.isValid() ? onInk : keyText);
        }
        if (c.block) {
            const qreal bs = r.width() * 0.22;
            paintBlock(p, QRectF(r.right() - bs - 3, r.top() + 3, bs, bs), c.block == ZX_BLOCK_EMPTY ? 0 : c.block,
                       on ? zxAccentInk() : keyText);
        }
        if (c.latch) {
            p.setPen(Qt::NoPen);
            p.setBrush(on ? zxAccentDarkColor() : QColor(255, 255, 255, 90));
            p.drawRoundedRect(QRectF(r.center().x() - r.width() * 0.18, r.bottom() - 3.5, r.width() * 0.36, 2), 1, 1);
        }
    }

    zxsession *m_session;
    std::function<void(int)> m_onPick;
    std::function<void(const QString &)> m_onHint;
    int m_style = 0;
    const zx_keycap *m_caps = nullptr;
    int m_n = 0;
    qreal m_unit = 50;
    float m_plateTop = 1.0f;
    std::vector<char> m_lit;
    bool m_showBindings = false;
    int m_map = -2;
    int m_hold = -1;             /* the key the mouse went down on */
    int m_holdIdx = -1;          /* ... while it is held (not dragged off) */

};

/* ---- KeyboardWindow ----------------------------------------------------------------------- */

class KeyboardWindow : public QWidget {
public:
    KeyboardWindow(zxsession *session, QWidget *parent);
    void present();
    void refresh();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void changeEvent(QEvent *e) override;
    bool focusNextPrevChild(bool) override { return false; }

private:
    void setMapState(int state);
    void bound(int target, const QString &what, const char *stolen);
    void pollCapture();

    zxsession *m_session;
    KeyboardSkin *m_skin = nullptr;
    QPushButton *m_mapButton = nullptr;
    ElidedLabel *m_hint = nullptr;
    QTimer m_captureTimer, m_heldTimer;
    uint32_t m_swallow = 0;
    int m_mapState = -2;
};

KeyboardWindow::KeyboardWindow(zxsession *session, QWidget *parent)
    : QWidget(parent, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint),
      m_session(session)
{
    setObjectName(QStringLiteral("keyboard"));
    setWindowTitle(QStringLiteral("Keyboard"));
    setProperty("zxHelpContext", QStringLiteral("keyboard"));
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(this);
    root->setSizeConstraint(QLayout::SetFixedSize);
    m_skin = new KeyboardSkin(session, [this](int t) { setMapState(t); },
                              [this](const QString &text) { m_hint->setText(text); });
    root->addWidget(m_skin, 0, Qt::AlignHCenter);

    auto *row = new QHBoxLayout;
    m_mapButton = new QPushButton(QStringLiteral("Map"));
    m_mapButton->setFocusPolicy(Qt::NoFocus);
    m_mapButton->setFixedWidth(qMax(m_mapButton->sizeHint().width(),
                                    m_mapButton->fontMetrics().horizontalAdvance(QStringLiteral("Done")) + 32));
    m_mapButton->setToolTip(QStringLiteral("Pick a key, then press a host key or a gamepad button to give it"));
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
    bindings->setToolTip(QStringLiteral("Show the host key and gamepad button each key has"));
    bindings->setChecked(zxsession_get_int(session, "keyboard_show_bindings", 0) > 0);
    connect(bindings, &QCheckBox::toggled, this, [this](bool on) {
        zxsession_set_int(m_session, "keyboard_show_bindings", on ? 1 : 0);
        m_skin->setShowBindings(on);
    });
    m_skin->setShowBindings(bindings->isChecked());
    row->addWidget(m_mapButton);
    row->addWidget(defaults);
    row->addWidget(bindings);
    row->addStretch(1);
    row->addWidget(zxHelpButton(QStringLiteral("keyboard")));
    root->addLayout(row);
    m_hint = new ElidedLabel(2);
    root->addWidget(m_hint);

    connect(&m_captureTimer, &QTimer::timeout, this, [this] { pollCapture(); });
    connect(&m_heldTimer, &QTimer::timeout, this, [this] { m_skin->pollHeld(); });
    setMapState(-2);
}

void KeyboardWindow::setMapState(int state)
{
    m_mapState = state;
    if (state == -2) {
        m_captureTimer.stop();
        zxsession_gamepad_capture_cancel(m_session);
        m_mapButton->setText(QStringLiteral("Map"));
        m_mapButton->setStyleSheet(QString());
        m_hint->setText(QStringLiteral("Click or hold a key with the mouse. Typing here goes to the Spectrum as in the main window."));
    } else if (state == -1) {
        m_captureTimer.stop();
        zxsession_gamepad_capture_cancel(m_session);
        m_mapButton->setText(QStringLiteral("Done"));
        m_mapButton->setStyleSheet(zxAccentFill());
        m_hint->setText(QStringLiteral("Click a key to remap it. Escape leaves Map."));
    } else {
        m_skin->releaseAll();
        m_hint->setText(QStringLiteral("Press a host key or a gamepad button for %1 (Escape cancels).")
                            .arg(local(zx_target_name(state))));
        zxsession_gamepad_capture_begin(m_session);
        m_captureTimer.start(50);
    }
    m_skin->setMap(m_mapState);
    m_skin->pollHeld();
}

void KeyboardWindow::bound(int target, const QString &what, const char *stolen)
{
    setMapState(-1);
    m_hint->setText(stolen[0] ? QStringLiteral("%1 is now %2 (taken from %3)").arg(local(zx_target_name(target)), what, local(stolen))
                              : QStringLiteral("%1 is now %2").arg(local(zx_target_name(target)), what));
}

void KeyboardWindow::pollCapture()
{
    int button;
    if (m_mapState < 0) { m_captureTimer.stop(); return; }
    if (!zxsession_gamepad_capture_poll(m_session, &button)) return;
    char stolen[128] = "";
    const int target = m_mapState;
    zxsession_binding_set_button(m_session, target, button, stolen, sizeof stolen);
    bound(target, local(zx_pad_button_name(button)), stolen);
}

void KeyboardWindow::present()
{
    m_skin->reload();
    show();
    raise();
}

void KeyboardWindow::refresh()
{
    m_skin->reload();
    if (isVisible()) m_skin->pollHeld();
}

void KeyboardWindow::showEvent(QShowEvent *e)
{
    m_skin->pollHeld();
    m_heldTimer.start(20);
    QWidget::showEvent(e);
}

void KeyboardWindow::hideEvent(QHideEvent *e)
{
    m_heldTimer.stop();
    setMapState(-2);
    m_skin->releaseAll();
    QWidget::hideEvent(e);
}

void KeyboardWindow::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::ActivationChange && !isActiveWindow()) {
        m_skin->releaseAll();
        zxsession_release_all(m_session);
        m_swallow = 0;
    }
    QWidget::changeEvent(e);
}

void KeyboardWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F10) {
        if (!e->isAutoRepeat()) hide();
        return;
    }
    if (e->key() == Qt::Key_F9) {
        if (!e->isAutoRepeat()) zxControllersToggle(parentWidget(), m_session);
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
        if (e->key() == Qt::Key_Escape) {
            m_swallow = ks;
            setMapState(m_mapState >= 0 ? -1 : -2);
            return;
        }
        if (m_mapState < 0 || !ks) return;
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
    if (!ks || zxIsAppKey(e)) { QWidget::keyPressEvent(e); return; }
    const int sa = zxsession_key_sysaction(m_session, ks);
    if (sa >= 0) {
        if (!e->isAutoRepeat()) zxsession_sysaction_post(m_session, sa);
        return;
    }
    if (!zxForwardKey(m_session, e, ks, true)) QWidget::keyPressEvent(e);
}

void KeyboardWindow::keyReleaseEvent(QKeyEvent *e)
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

QPointer<KeyboardWindow> g_window;

} // namespace

void zxKeyboardToggle(QWidget *parent, zxsession *session)
{
    if (!g_window) g_window = new KeyboardWindow(session, parent);
    if (g_window->isVisible()) g_window->hide();
    else g_window->present();
}

bool zxKeyboardVisible()
{
    return g_window && g_window->isVisible();
}

void zxKeyboardRefresh()
{
    if (g_window) g_window->refresh();
}
