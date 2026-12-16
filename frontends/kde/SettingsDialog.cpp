/*
 * SettingsDialog -- see SettingsDialog.h.
 *
 * Pages, as the Help describes them: Machine, Display, Audio, Input,
 * FujiNet. The settings keys are the session's (the shared settings.ini):
 * machine card_mode border aspect smooth enable_audio volume ay_stereo
 * tape_traps fastload accelerate_loader issue2 key_mode enable_gamepad
 * joy1_type joy2_type enable_fujinet fujinet_external fujinet_external_addr,
 * and the bindings.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <cstring>
#include <string>
#include <vector>

#include "KeyForward.h"
#include "controllers/ControllersWindow.h"
#include "help/HelpWindow.h"

namespace {

QString local(const char *s) { return QString::fromUtf8(s ? s : ""); }

/* A hint under a row: word-wrapped, dimmed. */
QLabel *note(const QString &text)
{
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color: palette(placeholder-text);"));
    return l;
}

QCheckBox *check(const QString &text, const QString &tip, zxsession *s, const char *key, int def)
{
    auto *b = new QCheckBox(text);
    b->setToolTip(tip);
    b->setChecked(zxsession_get_int(s, key, def) != 0);
    return b;
}

/* A page that scrolls when the dialog is smaller than it. */
QWidget *scrolled(QWidget *page)
{
    auto *area = new QScrollArea;
    area->setWidget(page);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    return area;
}

/* What needs a power cycle to take effect. The card mode is not here: it
 * power-cycles itself the moment it is changed. */
struct RestartState {
    int vals[12];
    QString addr;
    bool operator==(const RestartState &o) const
    {
        for (int i = 0; i < 12; ++i)
            if (vals[i] != o.vals[i]) return false;
        return addr == o.addr;
    }
};

RestartState restartState(zxsession *s)
{
    zxsession_start_opts o;
    zxsession_default_opts(s, &o);
    RestartState r = { { o.machine, o.ay_stereo, o.tape_traps, o.fastload, o.accelerate_loader, o.issue2,
                         o.enable_fujinet, o.external_fujinet, o.enable_audio, o.enable_gamepad, 0, 0 },
                       local(zxsession_get_str(s, "fujinet_external_addr", "")) };
    return r;
}

const char *const kPageContext[] = { "prefs/Machine", "prefs/Display", "prefs/Audio", "prefs/Input", "prefs/FujiNet" };

class PrefsDialog : public QDialog {
public:
    PrefsDialog(QWidget *parent, zxsession *session);
    bool restartNeeded() const { return !(m_start == restartState(m_s)); }
    bool controllersWanted() const { return m_openControllers; }

protected:
    /* Closing with the external FujiNet switched on and an address that is
     * not host:port would only fail at the restart: say so now. */
    void done(int r) override
    {
        char host[64];
        int port;
        if (m_external->isChecked() &&
            zxsession_parse_hostport(m_addr->text().trimmed().toUtf8().constData(), host, sizeof host, &port) != 0) {
            QMessageBox::warning(this, QStringLiteral("External FujiNet"),
                                 QStringLiteral("\"%1\" is not an address:port. Example: 127.0.0.1:%2")
                                     .arg(m_addr->text()).arg(ZXSESSION_BOIP_PORT));
            m_addr->setFocus();
            return;
        }
        QDialog::done(r);
    }

private:
    QWidget *machinePage();
    QWidget *displayPage();
    QWidget *audioPage();
    QWidget *inputPage();
    QWidget *fujinetPage();
    void syncMachineRows();
    void rebuildPads();
    QCheckBox *machineCheck(const QString &text, const QString &tip, const char *key);

    zxsession *m_s;
    RestartState m_start;

    QComboBox *m_machine = nullptr;
    QComboBox *m_cardMode = nullptr;
    QCheckBox *m_issue2 = nullptr;
    std::vector<QWidget *> m_cardRows;
    QFormLayout *m_padForm = nullptr;
    std::vector<QWidget *> m_padRows;
    unsigned m_padGen = 0;
    QCheckBox *m_external = nullptr;
    QLineEdit *m_addr = nullptr;
    bool m_openControllers = false;
};

PrefsDialog::PrefsDialog(QWidget *parent, zxsession *session)
    : QDialog(parent), m_s(session), m_start(restartState(session))
{
    setWindowTitle(QStringLiteral("Preferences"));
    resize(700, 800);
    auto *outer = new QVBoxLayout(this);
    auto *tabs = new QTabWidget;
    tabs->addTab(scrolled(machinePage()), QStringLiteral("Machine"));
    tabs->addTab(scrolled(displayPage()), QStringLiteral("Display"));
    tabs->addTab(scrolled(audioPage()), QStringLiteral("Audio"));
    tabs->addTab(scrolled(inputPage()), QStringLiteral("Input"));
    tabs->addTab(scrolled(fujinetPage()), QStringLiteral("FujiNet"));
    outer->addWidget(tabs, 1);
    outer->addWidget(note(QStringLiteral("The picture, the volume and the controls apply as you change them; the "
                                         "machine, tape, audio, gamepad and FujiNet options take effect by "
                                         "power-cycling the Spectrum when this window closes.")));

    /* Help, F1 and Ctrl+Shift+H (the app's shortcuts don't reach a modal
     * dialog) open the page's own */
    auto helpContext = [this, tabs] {
        setProperty("zxHelpContext", QString::fromLatin1(kPageContext[tabs->currentIndex()]));
    };
    helpContext();
    connect(tabs, &QTabWidget::currentChanged, this, helpContext);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close | QDialogButtonBox::Help);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::helpRequested, this, [this] { zxHelpFor(this); });
    for (const char *key : { "F1", "Ctrl+Shift+H" })
        new QShortcut(QKeySequence(QString::fromLatin1(key)), this, [this] { zxHelpFor(this); });
    outer->addWidget(buttons);

    syncMachineRows();
}

/* ---- Machine --------------------------------------------------------------- */

/* A checkbox bound to a settings key (a machine option: it takes effect at
 * the power cycle when the window closes). */
QCheckBox *PrefsDialog::machineCheck(const QString &text, const QString &tip, const char *key)
{
    auto *b = new QCheckBox(text);
    b->setToolTip(tip);
    b->setChecked(zxsession_get_int(m_s, key, 0) != 0);
    const std::string k = key;
    connect(b, &QCheckBox::toggled, this, [this, k](bool on) { zxsession_set_int(m_s, k.c_str(), on ? 1 : 0); });
    return b;
}

QWidget *PrefsDialog::machinePage()
{
    zxsession_start_opts o;
    zxsession_default_opts(m_s, &o);
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);

    m_machine = new QComboBox;
    for (int i = 0; i < ZX_MACHINE_COUNT; ++i)
        m_machine->addItem(local(zx_machine_name(i)));
    m_machine->setCurrentIndex(o.machine >= 0 && o.machine < ZX_MACHINE_COUNT ? o.machine : ZX_MACHINE_48K);
    connect(m_machine, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx < 0) return;
        zxsession_set_int(m_s, "machine", idx);
        syncMachineRows();
    });
    form->addRow(QStringLiteral("Model"), m_machine);

    m_cardMode = new QComboBox;
    for (int i = 0; i < ZX_CARD_MODE_COUNT; ++i) m_cardMode->addItem(local(zx_card_mode_name(i)));
    m_cardMode->setCurrentIndex(zxsession_card_mode(m_s));
    m_cardMode->setToolTip(QStringLiteral("What is in the edge connector. Changing it power-cycles the Spectrum."));
    connect(m_cardMode, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0 && idx != zxsession_card_mode(m_s)) zxsession_set_card_mode(m_s, idx);
        syncMachineRows();
    });
    form->addRow(QStringLiteral("Card"), m_cardMode);

    /* the card's own settings, applied at once */
    struct CardSetting { unsigned bit; const char *text, *tip; };
    const CardSetting settings[] = {
        { ZX_CARD_SET_RST8, "% statements (RST 8)", "The card answers RST 8: the % statements in BASIC" },
        { ZX_CARD_SET_ZXPRINTER, "ZX Printer", "Answer port FBh as a ZX Printer" },
        { ZX_CARD_SET_KEMPSTON, "Kempston port", "The Kempston joystick on the card's DE9" },
    };
    for (const CardSetting &cs : settings) {
        auto *b = new QCheckBox(QString::fromUtf8(cs.text));
        b->setToolTip(QString::fromUtf8(cs.tip));
        b->setChecked((zxsession_card_settings(m_s) & cs.bit) != 0);
        const unsigned bit = cs.bit;
        connect(b, &QCheckBox::toggled, this, [this, bit](bool on) {
            if (on) zxsession_card_set_settings(m_s, bit, 0);
            else zxsession_card_set_settings(m_s, 0, bit);
        });
        form->addRow(b);
        m_cardRows.push_back(b);
    }

    form->addRow(machineCheck(QStringLiteral("Tape traps"),
                              QStringLiteral("LOAD and SAVE go straight through the ROM's tape routines"), "tape_traps"));
    form->addRow(machineCheck(QStringLiteral("Fast loading"),
                              QStringLiteral("Run flat out while a tape plays"), "fastload"));
    form->addRow(machineCheck(QStringLiteral("Accelerate loaders"),
                              QStringLiteral("FUSE's loader acceleration for tapes with custom loaders"), "accelerate_loader"));
    m_issue2 = machineCheck(QStringLiteral("Issue 2 keyboard"),
                            QStringLiteral("The 16K/48K's Issue 2 keyboard behaviour on the unused bits"), "issue2");
    form->addRow(m_issue2);

    /* the built-in ROMs, read-only */
    auto *roms = new QTableWidget(zxsession_rom_item_count(), 4);
    roms->setHorizontalHeaderLabels({ QStringLiteral("ROM"), QStringLiteral("File"), QStringLiteral("Models"),
                                      QStringLiteral("CRC-32") });
    roms->verticalHeader()->setVisible(false);
    roms->setEditTriggers(QAbstractItemView::NoEditTriggers);
    roms->setSelectionMode(QAbstractItemView::NoSelection);
    roms->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    roms->horizontalHeader()->setStretchLastSection(true);
    roms->setMinimumHeight(180);
    for (int i = 0; i < zxsession_rom_item_count(); ++i) {
        const zx_rom_item *item = zxsession_rom_item(i);
        if (!item) continue;
        roms->setItem(i, 0, new QTableWidgetItem(local(item->name)));
        roms->setItem(i, 1, new QTableWidgetItem(local(item->file)));
        roms->setItem(i, 2, new QTableWidgetItem(local(item->machines)));
        roms->setItem(i, 3, new QTableWidgetItem(QStringLiteral("%1").arg(item->crc, 8, 16, QLatin1Char('0')).toUpper()));
    }
    auto *group = new QGroupBox(QStringLiteral("Built-in ROMs"));
    auto *gv = new QVBoxLayout(group);
    gv->addWidget(note(QStringLiteral("The Spectrum's ROMs are part of the app (see COMPLIANCE.md); nothing to import.")));
    gv->addWidget(roms);
    form->addRow(group);
    return page;
}

/* The rows that only apply to one model or to a card. */
void PrefsDialog::syncMachineRows()
{
    const int model = m_machine->currentIndex();
    const bool card = m_cardMode->currentIndex() != ZX_CARD_OFF;
    for (QWidget *w : m_cardRows) w->setEnabled(card);
    m_issue2->setEnabled(!zx_machine_is_128k(model));
}

/* ---- Display ---------------------------------------------------------------- */

QWidget *PrefsDialog::displayPage()
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);

    auto *border = new QComboBox;
    for (int i = 0; i < ZX_BORDER_COUNT; ++i) border->addItem(local(zx_border_name(i)));
    border->setCurrentIndex(zxsession_get_int(m_s, "border", ZX_BORDER_FULL));
    border->setToolTip(QStringLiteral("How much border shows: applies on the next frame"));
    connect(border, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) zxsession_set_border(m_s, idx);
    });
    form->addRow(QStringLiteral("Border"), border);

    /* "aspect" is 0 for the TV's shape (the default), 1 for square dots */
    auto *aspect = new QComboBox;
    aspect->addItems({ QStringLiteral("TV shape"), QStringLiteral("Square dots") });
    aspect->setCurrentIndex(zxsession_get_int(m_s, "aspect", 0) == 0 ? 0 : 1);
    connect(aspect, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) zxsession_set_int(m_s, "aspect", idx);
    });
    form->addRow(QStringLiteral("Aspect"), aspect);
    auto *smooth = check(QStringLiteral("Smooth scaling"),
                         QStringLiteral("Blend the pixels when the picture is stretched; off keeps them sharp"),
                         m_s, "smooth", 0);
    connect(smooth, &QCheckBox::toggled, this, [this](bool on) { zxsession_set_int(m_s, "smooth", on ? 1 : 0); });
    form->addRow(smooth);
    return page;
}

/* ---- Audio ------------------------------------------------------------------ */

QWidget *PrefsDialog::audioPage()
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    auto *snd = check(QStringLiteral("Enable audio"), QStringLiteral("Open the system audio device"),
                      m_s, "enable_audio", 1);
    connect(snd, &QCheckBox::toggled, this, [this](bool on) { zxsession_set_int(m_s, "enable_audio", on ? 1 : 0); });
    form->addRow(snd);
    auto *volume = new QSlider(Qt::Horizontal);
    volume->setRange(0, 100);
    volume->setValue(zxsession_get_int(m_s, "volume", 100));
    auto *percent = new QLabel(QStringLiteral("%1%").arg(volume->value()));
    percent->setMinimumWidth(percent->fontMetrics().horizontalAdvance(QStringLiteral("100%")));
    connect(volume, &QSlider::valueChanged, this, [this, percent](int v) {
        zxsession_set_volume(m_s, v);
        percent->setText(QStringLiteral("%1%").arg(v));
    });
    auto *row = new QHBoxLayout;
    row->addWidget(volume, 1);
    row->addWidget(percent);
    form->addRow(QStringLiteral("Volume"), row);

    /* "ay_stereo": 0 mono, 1 ACB, 2 ABC */
    auto *ay = new QComboBox;
    ay->addItems({ QStringLiteral("Mono"), QStringLiteral("ACB"), QStringLiteral("ABC") });
    ay->setCurrentIndex(qBound(0, zxsession_get_int(m_s, "ay_stereo", 1), 2));
    ay->setToolTip(QStringLiteral("How the AY's three channels are placed (128K and later)"));
    connect(ay, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) zxsession_set_int(m_s, "ay_stereo", idx);
    });
    form->addRow(QStringLiteral("AY stereo"), ay);
    return page;
}

/* ---- Input ----------------------------------------------------------------------- */

QWidget *PrefsDialog::inputPage()
{
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    auto *top = new QFormLayout;
    auto *mode = new QComboBox;
    mode->addItems({ QStringLiteral("Natural (characters)"), QStringLiteral("Positional (keys by position)") });
    mode->setCurrentIndex(zxsession_key_mode(m_s) == ZX_KEYMODE_POSITIONAL ? 1 : 0);
    mode->setToolTip(QStringLiteral("Natural: what you type is what the Spectrum gets (Ctrl is SYMBOL SHIFT). "
                                    "Positional: keys by place on the matrix, for games."));
    connect(mode, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx < 0) return;
        zxsession_set_key_mode(m_s, idx);
        zxsession_set_int(m_s, "key_mode", idx);
    });
    top->addRow(QStringLiteral("Keyboard"), mode);

    /* each joystick's interface */
    for (int port = 0; port < ZX_PLAYERS; ++port) {
        auto *box = new QComboBox;
        for (int t = 0; t < ZX_JOYTYPE_COUNT; ++t) box->addItem(local(zx_joytype_name(t)), t);
        box->setCurrentIndex(qMax(0, box->findData(zxsession_joy_type(m_s, port))));
        box->setToolTip(QStringLiteral("What the machine sees this joystick as"));
        connect(box, &QComboBox::currentIndexChanged, this, [this, port, box](int idx) {
            if (idx >= 0) zxsession_set_joy_type(m_s, port, box->itemData(idx).toInt());
        });
        top->addRow(QStringLiteral("Joystick %1").arg(port + 1), box);
    }
    auto *gp = check(QStringLiteral("Enable gamepads"), QStringLiteral("Poll USB and Bluetooth gamepads"),
                     m_s, "enable_gamepad", 1);
    connect(gp, &QCheckBox::toggled, this, [this](bool on) { zxsession_set_int(m_s, "enable_gamepad", on ? 1 : 0); });
    top->addRow(gp);
    v->addLayout(top);

    /* one row per pad, refreshed as they come and go */
    auto *pads = new QGroupBox(QStringLiteral("Gamepads"));
    auto *pv = new QVBoxLayout(pads);
    pv->addWidget(note(QStringLiteral("The first pad is Joystick 1, the next Joystick 2, unless chosen here.")));
    m_padForm = new QFormLayout;
    pv->addLayout(m_padForm);
    v->addWidget(pads);
    m_padGen = zxsession_gamepad_generation(m_s);
    rebuildPads();
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] {
        const unsigned gen = zxsession_gamepad_generation(m_s);
        if (gen == m_padGen) return;
        m_padGen = gen;
        rebuildPads();
    });
    timer->start(1000);

    /* the keys and buttons are remapped in the Controllers and Keyboard windows */
    auto *controls = new QGroupBox(QStringLiteral("Controls"));
    auto *cv = new QVBoxLayout(controls);
    cv->addWidget(note(QStringLiteral("Every key, joystick direction and gamepad button is remapped with Map in "
                                      "the Controllers window (F9) and the Keyboard window (F10).")));
    auto *row = new QHBoxLayout;
    auto *open = new QPushButton(QStringLiteral("Open Controllers"));
    connect(open, &QPushButton::clicked, this, [this] {
        m_openControllers = true;
        accept();
    });
    auto *reset = new QPushButton(QStringLiteral("Reset Controls"));
    reset->setToolTip(QStringLiteral("Put every key and gamepad button back to its default"));
    connect(reset, &QPushButton::clicked, this, [this] { zxsession_bindings_reset(m_s); });
    row->addWidget(open);
    row->addWidget(reset);
    row->addStretch(1);
    cv->addLayout(row);
    v->addWidget(controls);
    v->addStretch(1);
    return page;
}

void PrefsDialog::rebuildPads()
{
    for (QWidget *w : m_padRows) m_padForm->removeRow(w);
    m_padRows.clear();
    const int n = zxsession_gamepad_count(m_s);
    if (n == 0) {
        auto *l = note(QStringLiteral("No gamepads connected: plug one in and it is picked up as it appears."));
        m_padForm->addRow(l);
        m_padRows.push_back(l);
        return;
    }
    for (int i = 0; i < n && i < 8; ++i) {
        char name[128];
        zxsession_gamepad_name(m_s, i, name, sizeof name);
        auto *box = new QComboBox;
        box->addItems({ QStringLiteral("Automatic"), QStringLiteral("Joystick 1"), QStringLiteral("Joystick 2") });
        const int assign = zxsession_gamepad_assignment(m_s, i);
        box->setCurrentIndex(assign < 0 || assign > 1 ? 0 : assign + 1);
        const int eff = zxsession_gamepad_effective_port(m_s, i);
        box->setToolTip(eff >= 0 ? QStringLiteral("Driving joystick %1").arg(eff + 1) : QStringLiteral("Driving no joystick"));
        connect(box, &QComboBox::currentIndexChanged, box, [this, i](int idx) {
            zxsession_gamepad_assign(m_s, i, idx - 1);
        });
        m_padForm->addRow(local(name), box);
        m_padRows.push_back(box);
    }
}

/* ---- FujiNet ---------------------------------------------------------------- */

QWidget *PrefsDialog::fujinetPage()
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    auto *fuji = check(QStringLiteral("Enable FujiNet"),
                       QStringLiteral("Run the in-process FujiNet the card dials into. Off means no "
                                      "network and a link-down card."), m_s, "enable_fujinet", 1);
    connect(fuji, &QCheckBox::toggled, this, [this](bool on) { zxsession_set_int(m_s, "enable_fujinet", on ? 1 : 0); });
    form->addRow(fuji);

    m_external = check(QStringLiteral("Use external FujiNet"),
                       QStringLiteral("Skip the built-in FujiNet and dial another instance at this address. "
                                      "Start that instance listening on the same port."),
                       m_s, "fujinet_external", 0);
    connect(m_external, &QCheckBox::toggled, this, [this](bool on) {
        zxsession_set_int(m_s, "fujinet_external", on ? 1 : 0);
        m_addr->setEnabled(on);
    });
    form->addRow(m_external);

    m_addr = new QLineEdit(local(zxsession_get_str(m_s, "fujinet_external_addr", "")));
    m_addr->setPlaceholderText(QStringLiteral("127.0.0.1:%1").arg(ZXSESSION_BOIP_PORT));
    m_addr->setEnabled(m_external->isChecked());
    /* valid text (or none, meaning the default) is saved; anything else is
     * shown in red and not saved */
    connect(m_addr, &QLineEdit::textChanged, this, [this](const QString &text) {
        char host[64];
        int port;
        const QByteArray addr = text.trimmed().toUtf8();
        if (zxsession_parse_hostport(addr.constData(), host, sizeof host, &port) != 0) {
            m_addr->setStyleSheet(QStringLiteral("QLineEdit { color: #d83b3b; }"));
            return;
        }
        m_addr->setStyleSheet(QString());
        zxsession_set_str(m_s, "fujinet_external_addr", addr.constData());
    });
    form->addRow(QStringLiteral("Address"), m_addr);
    form->addRow(note(QStringLiteral("host:port, or just a port; empty means 127.0.0.1:%1. The card dials "
                                     "this BoIP address, as it does the built-in FujiNet's.")
                          .arg(ZXSESSION_BOIP_PORT)));

    const bool external = zxsession_fujinet_external(m_s) != 0;
    const QString url = local(zxsession_fujinet_webui_url(m_s));
    auto *web = new QLabel(external ? QStringLiteral("FujiNet is external") : url.toHtmlEscaped());
    web->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *open = new QPushButton(QStringLiteral("Open"));
    open->setToolTip(QStringLiteral("Open FujiNet's web UI in the browser"));
    open->setEnabled(!external && zxsession_fujinet_running(m_s));
    connect(open, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    auto *row = new QHBoxLayout;
    row->addWidget(web, 1);
    row->addWidget(open);
    form->addRow(QStringLiteral("Web UI"), row);
    return page;
}


} // namespace

/* ---- the public entry point ------------------------------------------------- */

bool SettingsDialog::run(QWidget *parent, zxsession *session)
{
    PrefsDialog dlg(parent, session);
    dlg.exec();
    if (dlg.controllersWanted() && !zxControllersVisible()) zxControllersToggle(parent, session);
    return dlg.restartNeeded();
}
