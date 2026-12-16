/*
 * MainWindow -- see MainWindow.h.
 *
 * Plain Qt6 Widgets, deliberately not KDE Frameworks: it picks up Breeze
 * through the platform theme anyway, and staying framework-free keeps this
 * frontend usable outside a KDE session.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "MainWindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QButtonGroup>
#include <QSaveFile>
#include <QUrl>
#include <QVBoxLayout>

#include "DisplayWidget.h"
#include "FujiNetWindows.h"
#include "KeyForward.h"
#include "SettingsDialog.h"
#include "SoftDisplayWidget.h"
#include "controllers/ControllersWindow.h"
#include "controllers/KeyboardWindow.h"
#include "debugger/DebuggerWindow.h"
#include "help/HelpWindow.h"

namespace {

/* name filters with both cases of every extension (Linux matches exactly) */
QString filterFor(const QString &label, const QStringList &exts)
{
    QStringList pats;
    for (const QString &e : exts) pats << QStringLiteral("*.") + e << QStringLiteral("*.") + e.toUpper();
    return QStringLiteral("%1 (%2)").arg(label, pats.join(QLatin1Char(' ')));
}

const QStringList kTapeExts = { QStringLiteral("tap"), QStringLiteral("tzx"), QStringLiteral("pzx"),
                                QStringLiteral("csw"), QStringLiteral("wav") };
const QStringList kSnapExts = { QStringLiteral("sna"), QStringLiteral("z80"), QStringLiteral("szx"),
                                QStringLiteral("sp"), QStringLiteral("snp"), QStringLiteral("zxs") };
const QStringList kDiskExts = { QStringLiteral("dsk") };

QString allMediaFilter()
{
    QStringList all = kTapeExts + kSnapExts + kDiskExts + QStringList{ QStringLiteral("zip") };
    return filterFor(QStringLiteral("All Spectrum files"), all) + QStringLiteral(";;") +
           filterFor(QStringLiteral("Tapes"), kTapeExts) + QStringLiteral(";;") +
           filterFor(QStringLiteral("Snapshots"), kSnapExts) + QStringLiteral(";;") +
           filterFor(QStringLiteral("+3 disks"), kDiskExts + QStringList{ QStringLiteral("zip") }) +
           QStringLiteral(";;All files (*)");
}

QString local(const char *s) { return QString::fromUtf8(s ? s : ""); }

bool envOn(const char *name)
{
    const QByteArray v = qgetenv(name);
    return !v.isEmpty() && v[0] != '0';
}

/* A status line that elides instead of widening the window. */
class ElidedLabel : public QLabel {
public:
    QSize minimumSizeHint() const override { return QSize(40, QLabel::minimumSizeHint().height()); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QRect r = contentsRect();
        p.setPen(palette().color(foregroundRole()));
        p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(text(), Qt::ElideRight, r.width()));
    }
};

/* A refusal with a Help button that opens the topic that explains it. */
void warnWithHelp(QWidget *parent, const QString &title, const QString &text, const QString &helpContext)
{
    QMessageBox box(QMessageBox::Warning, title, text, QMessageBox::Ok, parent);
    QPushButton *help = box.addButton(QStringLiteral("Help"), QMessageBox::HelpRole);
    box.exec();
    if (box.clickedButton() == help) zxHelpShow(parent, helpContext);
}

} // namespace


MainWindow::MainWindow(zxsession *session, QWidget *parent)
    : QMainWindow(parent), m_session(session)
{
    setWindowTitle(QStringLiteral("FujiNet Go ZX Spectrum"));
    setProperty("zxHelpContext", QStringLiteral("main"));
    /* 4:3 at 960 x 720, and the chrome */
    resize(960, 720 + 90);
    setAcceptDrops(true);

    auto *central = new QWidget;
    m_stack = new QVBoxLayout(central);
    m_stack->setContentsMargins(0, 0, 0, 0);
    m_stack->setSpacing(0);

    if (envOn("ZXS_SOFTWARE_DISPLAY")) {
        /* a rig with no usable GPU (a private Xvnc: its GL swap stalls the
         * event loop to one turn a second) paints in software from the start */
        auto *soft = new SoftDisplayWidget(session, central);
        m_display = soft;
        m_stack->addWidget(soft, 1);
        setCentralWidget(central);
    } else {
        auto *gpu = new DisplayWidget(session, central);
        m_display = gpu;
        m_stack->addWidget(gpu, 1);
        setCentralWidget(central);
        /* No usable GPU device: fall back to painting in software */
        connect(gpu, &QRhiWidget::renderFailed, this, &MainWindow::useSoftwareDisplay, Qt::QueuedConnection);
    }

    m_dot = new QLabel(QStringLiteral("●"));
    auto *status = new ElidedLabel;
    status->setText(QStringLiteral("Starting..."));
    status->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_status = status;
    m_mode = new QLabel;
    m_tape = new QLabel;
    m_paste = new QLabel;
    statusBar()->addWidget(m_dot);
    statusBar()->addWidget(m_status, 1);
    for (QLabel *l : { m_paste, m_tape, m_mode }) statusBar()->addPermanentWidget(l);

    m_toast = new QLabel(this);
    m_toast->setWordWrap(true);
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_toast->setAlignment(Qt::AlignCenter);
    m_toast->setStyleSheet(QStringLiteral(
        "background: rgba(30, 30, 30, 235); color: white; border-radius: 8px; padding: 8px 14px;"));
    m_toast->hide();
    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, m_toast, &QWidget::hide);

    buildMenus();
    buildToolBar();
    applyPicture();

    /* One timer for the news the other threads leave: the gamepad thread
     * cannot call into Qt, so it posts system actions and gamepad events and
     * this takes them. */
    m_padGen = zxsession_gamepad_generation(session);
    connect(&m_tick, &QTimer::timeout, this, &MainWindow::tick);
    m_tick.start(100);
    updateStatus();
}

/* ---- starting ------------------------------------------------------------- */

void MainWindow::start()
{
    if (zxsession_start(m_session, nullptr) != 0)
        QMessageBox::warning(this, QStringLiteral("Cannot Start the Spectrum"),
                             local(zxsession_last_error(m_session)));
    zxsession_set_key_mode(m_session, zxsession_get_int(m_session, "key_mode", ZX_KEYMODE_NATURAL));
    /* the frame's size is known only now */
    applyPicture();
    m_display->widget()->setFocus();
    updateStatus();
    syncMenus();
    openAtLaunch();
}

/* The env hooks that open the other windows at launch, once the event loop
 * runs: attaching the debugger before the machine exists would not stop it. */
void MainWindow::openAtLaunch()
{
    if (envOn("ZXS_OPEN_CONTROLLERS"))
        QTimer::singleShot(0, this, [this] { toggleControllers(); });
    if (envOn("ZXS_OPEN_KEYBOARD"))
        QTimer::singleShot(0, this, [this] { toggleKeyboard(); });
    if (envOn("ZXS_OPEN_DEBUGGER"))
        QTimer::singleShot(0, this, [this] { DebuggerWindow::showFor(this, m_session); });
    if (envOn("ZXS_OPEN_SETTINGS"))
        QTimer::singleShot(0, this, &MainWindow::showSettings);
}

/* ---- the toolbar ---------------------------------------------------------- */

void MainWindow::buildToolBar()
{
    auto *bar = addToolBar(QStringLiteral("Card"));
    bar->setObjectName(QStringLiteral("cardbar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    setContextMenuPolicy(Qt::NoContextMenu);

    /* the two-segment switch: the card's FujiNet | SpectraNet mode */
    auto *seg = new QWidget;
    auto *sl = new QHBoxLayout(seg);
    sl->setContentsMargins(4, 2, 4, 2);
    sl->setSpacing(0);
    auto makeSeg = [&](const QString &text, bool left) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setCheckable(true);
        b->setAutoRaise(false);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumWidth(96);
        b->setStyleSheet(QStringLiteral(
            "QToolButton { border: 1px solid palette(mid); padding: 5px 14px; %1 }"
            "QToolButton:checked { %2 font-weight: bold; }"
            "QToolButton:disabled { color: palette(mid); }")
                             .arg(left ? QStringLiteral("border-top-left-radius: 6px; border-bottom-left-radius: 6px;")
                                       : QStringLiteral("border-top-right-radius: 6px; border-bottom-right-radius: 6px; border-left: none;"),
                                  zxAccentFill()));
        sl->addWidget(b);
        return b;
    };
    m_segFuji = makeSeg(QStringLiteral("FujiNet"), true);
    m_segSpectra = makeSeg(QStringLiteral("SpectraNet"), false);
    m_segFuji->setToolTip(QStringLiteral("The card's own ROM: CONFIG, the %-statements and cartridges. Power-cycles."));
    m_segSpectra->setToolTip(QStringLiteral("The real SpectraNet firmware over FujiNet. Power-cycles."));
    connect(m_segFuji, &QToolButton::clicked, this, [this] { setCardMode(ZX_CARD_FUJINET); });
    connect(m_segSpectra, &QToolButton::clicked, this, [this] { setCardMode(ZX_CARD_SPECTRANET); });
    bar->addWidget(seg);

    m_nmi = new QToolButton;
    m_nmi->setText(QStringLiteral("NMI"));
    m_nmi->setFocusPolicy(Qt::NoFocus);
    m_nmi->setToolTip(QStringLiteral("The card's button: press for its NMI menu; hold for 2 seconds to leave SpectraNet"));
    connect(m_nmi, &QToolButton::pressed, this, [this] { zxsession_card_button(m_session, 1); });
    connect(m_nmi, &QToolButton::released, this, [this] { zxsession_card_button(m_session, 0); });
    bar->addWidget(m_nmi);
    bar->addSeparator();

    QAction *reset = bar->addAction(QStringLiteral("Reset"), this, [this] {
        zxsession_reset(m_session);
        toast(QStringLiteral("Reset"));
    });
    reset->setToolTip(QStringLiteral("Reset: the card restarts what it last booted, or CONFIG"));
    QAction *power = bar->addAction(QStringLiteral("Power Cycle"), this, [this] { restartSession(); });
    power->setToolTip(QStringLiteral("Power the Spectrum off and on"));
    for (QAction *a : { reset, power })
        if (auto *w = qobject_cast<QToolButton *>(bar->widgetForAction(a))) w->setFocusPolicy(Qt::NoFocus);
    syncToolBar();
}

void MainWindow::syncToolBar()
{
    if (!m_segFuji) return;          /* the menus sync before the bar exists */
    const bool card = zxsession_card_mode(m_session) != ZX_CARD_OFF;
    int running = zxsession_card_running_mode(m_session);
    if (running == ZX_CARD_OFF) running = zxsession_card_mode(m_session);
    for (QToolButton *b : { m_segFuji, m_segSpectra }) b->setEnabled(card);
    m_segFuji->setChecked(card && running == ZX_CARD_FUJINET);
    m_segSpectra->setChecked(card && running == ZX_CARD_SPECTRANET);
    m_nmi->setEnabled(card);
}

/* The switch: another mode power-cycles the Spectrum by itself; the one
 * already selected but not running (SpectraNet left by holding the button)
 * is a power cycle, which starts it again. */
void MainWindow::setCardMode(int mode)
{
    const int chosen = zxsession_card_mode(m_session);
    if (chosen == mode && (mode == ZX_CARD_OFF || zxsession_card_running_mode(m_session) == mode)) {
        syncMenus();
        return;
    }
    if (zxsession_card_mode(m_session) != mode) {
        zxsession_set_card_mode(m_session, mode);
        toast(QStringLiteral("%1: power cycled").arg(local(zx_card_mode_name(mode))));
        zxControllersRefresh();
        zxKeyboardRefresh();
        applyPicture();
        updateStatus();
        syncMenus();
    } else {
        restartSession();
    }
    syncToolBar();
}

/* ---- menus ---------------------------------------------------------------- */

void MainWindow::buildMenus()
{
    /* No mnemonics on the menu bar: Alt is SYMBOL SHIFT in Natural mode. */
    QMenu *file = menuBar()->addMenu(QStringLiteral("File"));
    file->addAction(QStringLiteral("&Open…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), this, &MainWindow::openFile);
    file->addAction(QStringLiteral("&Save Snapshot…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this,
                    &MainWindow::saveSnapshot);
    file->addSeparator();
    file->addAction(QStringLiteral("&Import to SD…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I), this,
                    &MainWindow::importToSd);
    file->addAction(QStringLiteral("Open S&D Folder"), this, &MainWindow::openSdFolder);
    file->addSeparator();
    file->addAction(QStringLiteral("&Quit"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Q), this,
                    [this] { close(); });

    QMenu *edit = menuBar()->addMenu(QStringLiteral("Edit"));
    edit->addAction(QStringLiteral("&Paste"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V), this,
                    &MainWindow::pasteText);
    m_cancelPasteAction = edit->addAction(QStringLiteral("Ca&ncel Paste"), this, [this] {
        zxsession_paste_cancel(m_session);
        updateStatus();
    });
    connect(edit, &QMenu::aboutToShow, this, &MainWindow::syncMenus);

    QMenu *machine = menuBar()->addMenu(QStringLiteral("Machine"));
    QMenu *model = machine->addMenu(QStringLiteral("&Model"));
    auto *models = new QActionGroup(this);
    for (int i = 0; i < ZX_MACHINE_COUNT; ++i) {
        m_modelActions[i] = model->addAction(local(zx_machine_name(i)));
        m_modelActions[i]->setCheckable(true);
        models->addAction(m_modelActions[i]);
        connect(m_modelActions[i], &QAction::triggered, this, [this, i] { setModel(i); });
    }
    QMenu *card = machine->addMenu(QStringLiteral("&Card"));
    auto *cards = new QActionGroup(this);
    for (int i = 0; i < ZX_CARD_MODE_COUNT; ++i) {
        m_cardActions[i] = card->addAction(local(zx_card_mode_name(i)));
        m_cardActions[i]->setCheckable(true);
        cards->addAction(m_cardActions[i]);
        connect(m_cardActions[i], &QAction::triggered, this, [this, i] { setCardMode(i); });
    }
    card->addSeparator();
    card->addAction(QStringLiteral("Card &Button"), this, &MainWindow::cardButtonTap);
    card->addSeparator();
    struct CardSet { unsigned bit; const char *text; QAction **slot; };
    for (const CardSet &cs : { CardSet{ ZX_CARD_SET_RST8, "% &Statements", &m_rst8Action },
                               CardSet{ ZX_CARD_SET_ZXPRINTER, "ZX &Printer", &m_printerAction },
                               CardSet{ ZX_CARD_SET_KEMPSTON, "&Kempston Port", &m_kempstonAction } }) {
        QAction *a = card->addAction(QString::fromUtf8(cs.text));
        a->setCheckable(true);
        *cs.slot = a;
        const unsigned bit = cs.bit;
        connect(a, &QAction::triggered, this, [this, bit](bool on) {
            if (on) zxsession_card_set_settings(m_session, bit, 0);
            else zxsession_card_set_settings(m_session, 0, bit);
        });
    }
    machine->addSeparator();
    machine->addAction(QStringLiteral("&Reset"), this, [this] {
        zxsession_reset(m_session);
        toast(QStringLiteral("Reset"));
    });
    machine->addAction(QStringLiteral("Power &Cycle"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), this,
                       [this] { restartSession(); });
    m_pauseAction = machine->addAction(QStringLiteral("&Pause"));
    m_pauseAction->setCheckable(true);
    connect(m_pauseAction, &QAction::triggered, this, [this](bool on) {
        zxsession_set_paused(m_session, on ? 1 : 0);
        updateStatus();
    });
    machine->addSeparator();
    machine->addAction(QStringLiteral("P&references…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Comma), this,
                       &MainWindow::showSettings);
    connect(machine, &QMenu::aboutToShow, this, &MainWindow::syncMenus);

    QMenu *tape = menuBar()->addMenu(QStringLiteral("Tape"));
    tape->addAction(QStringLiteral("&Insert…"), this, &MainWindow::insertTape);
    m_tapePlayAction = tape->addAction(QStringLiteral("&Play / Stop"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P),
                                       this, [this] {
                                           zxsession_tape_play(m_session);
                                           updateStatus();
                                       });
    m_tapeRewindAction = tape->addAction(QStringLiteral("&Rewind"), this, [this] {
        zxsession_tape_rewind(m_session);
        updateStatus();
    });
    m_tapeEjectAction = tape->addAction(QStringLiteral("&Eject"), this, [this] {
        zxsession_tape_eject(m_session);
        updateStatus();
    });
    connect(tape, &QMenu::aboutToShow, this, &MainWindow::syncMenus);

    m_diskMenu = menuBar()->addMenu(QStringLiteral("Disk"));
    m_diskMenu->addAction(QStringLiteral("&Insert…"), this, &MainWindow::insertDisk);
    m_diskEjectAction = m_diskMenu->addAction(QStringLiteral("&Eject"), this, [this] {
        zxsession_disk_eject(m_session, 0);
        toast(QStringLiteral("Disk ejected"));
    });
    connect(m_diskMenu, &QMenu::aboutToShow, this, &MainWindow::syncMenus);

    QMenu *view = menuBar()->addMenu(QStringLiteral("View"));
    view->addAction(QStringLiteral("&Controllers"), QKeySequence(Qt::Key_F9), this, &MainWindow::toggleControllers);
    view->addAction(QStringLiteral("&Keyboard"), QKeySequence(Qt::Key_F10), this, &MainWindow::toggleKeyboard);
    view->addAction(QStringLiteral("&Debugger"), QKeySequence(Qt::Key_F12), this,
                    [this] { DebuggerWindow::toggleFor(this, m_session); });
    view->addSeparator();
    view->addAction(QStringLiteral("&Full Screen"), QKeySequence(Qt::Key_F11), this, [this] {
        if (isFullScreen()) showNormal(); else showFullScreen();
    });
    QMenu *border = view->addMenu(QStringLiteral("&Border"));
    auto *borders = new QActionGroup(this);
    for (int i = 0; i < ZX_BORDER_COUNT; ++i) {
        m_borderActions[i] = border->addAction(local(zx_border_name(i)));
        m_borderActions[i]->setCheckable(true);
        borders->addAction(m_borderActions[i]);
        connect(m_borderActions[i], &QAction::triggered, this, [this, i] { setBorder(i); });
    }
    QMenu *keys = view->addMenu(QStringLiteral("Key &Mode"));
    auto *modes = new QActionGroup(this);
    m_typingAction = keys->addAction(QStringLiteral("&Natural"));
    m_positionalAction = keys->addAction(QStringLiteral("&Positional"));
    for (QAction *a : { m_typingAction, m_positionalAction }) {
        a->setCheckable(true);
        modes->addAction(a);
    }
    connect(m_typingAction, &QAction::triggered, this, [this] { setKeyMode(ZX_KEYMODE_NATURAL); });
    connect(m_positionalAction, &QAction::triggered, this, [this] { setKeyMode(ZX_KEYMODE_POSITIONAL); });
    connect(view, &QMenu::aboutToShow, this, &MainWindow::syncMenus);

    QMenu *fuji = menuBar()->addMenu(QStringLiteral("FujiNet"));
    fuji->addAction(QStringLiteral("Open &Web UI"), this, [this] {
        if (zxsession_fujinet_external(m_session)) {
            toast(QStringLiteral("FujiNet is external: use its own web UI"));
            return;
        }
        if (!zxsession_fujinet_running(m_session)) {
            toast(QStringLiteral("FujiNet is off (Preferences ▸ FujiNet)"));
            return;
        }
        fujinet_config_show(this, m_session);
    });
    fuji->addAction(QStringLiteral("Console &Log"), this, [this] {
        if (zxsession_fujinet_external(m_session)) {
            toast(QStringLiteral("FujiNet is external: see its own console"));
            return;
        }
        fujinet_log_show(this, m_session);
    });
    fuji->addAction(QStringLiteral("&Restart FujiNet"), this, [this] {
        restartSession();
        toast(QStringLiteral("FujiNet restarted"));
    });

    QMenu *help = menuBar()->addMenu(QStringLiteral("Help"));
    QAction *helpAct = help->addAction(QStringLiteral("FujiNet Go ZX Spectrum &Help"));
    helpAct->setShortcuts({ QKeySequence(Qt::Key_F1), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H) });
    helpAct->setShortcutContext(Qt::ApplicationShortcut);
    addAction(helpAct);
    connect(helpAct, &QAction::triggered, this, [this] {
        zxHelpFor(QApplication::activeWindow() ? QApplication::activeWindow() : this);
    });
    help->addSeparator();
    help->addAction(QStringLiteral("&About FujiNet Go ZX Spectrum"), this, &MainWindow::showAbout);
    syncMenus();
}

/* The state of the checkable items. */
void MainWindow::syncMenus()
{
    const int model = zxsession_get_int(m_session, "machine", ZX_MACHINE_48K);
    for (int i = 0; i < ZX_MACHINE_COUNT; ++i) m_modelActions[i]->setChecked(i == model);
    const int cm = zxsession_card_mode(m_session);
    for (int i = 0; i < ZX_CARD_MODE_COUNT; ++i) m_cardActions[i]->setChecked(i == cm);
    const unsigned set = zxsession_card_settings(m_session);
    m_rst8Action->setChecked((set & ZX_CARD_SET_RST8) != 0);
    m_printerAction->setChecked((set & ZX_CARD_SET_ZXPRINTER) != 0);
    m_kempstonAction->setChecked((set & ZX_CARD_SET_KEMPSTON) != 0);
    for (QAction *a : { m_rst8Action, m_printerAction, m_kempstonAction }) a->setEnabled(cm != ZX_CARD_OFF);
    const int border = zxsession_get_int(m_session, "border", ZX_BORDER_FULL);
    for (int i = 0; i < ZX_BORDER_COUNT; ++i) m_borderActions[i]->setChecked(i == border);
    m_pauseAction->setChecked(zxsession_is_paused(m_session) != 0);
    const bool pos = zxsession_key_mode(m_session) == ZX_KEYMODE_POSITIONAL;
    m_typingAction->setChecked(!pos);
    m_positionalAction->setChecked(pos);
    zx_tape_state ts;
    zxsession_tape_state(m_session, &ts);
    m_tapePlayAction->setEnabled(ts.loaded != 0);
    m_tapeRewindAction->setEnabled(ts.loaded != 0);
    m_tapeEjectAction->setEnabled(ts.loaded != 0);
    const bool disk = zx_machine_has_disk(model) != 0;
    m_diskMenu->setEnabled(disk);
    char name[64];
    m_diskEjectAction->setEnabled(disk && zxsession_disk_loaded(m_session, 0, name, sizeof name) != 0);
    m_cancelPasteAction->setEnabled(zxsession_paste_pending(m_session) > 0);
    syncToolBar();
}

void MainWindow::setKeyMode(int mode)
{
    zxsession_set_key_mode(m_session, mode);
    zxsession_set_int(m_session, "key_mode", mode);
    updateStatus();
}

void MainWindow::setBorder(int border)
{
    zxsession_set_border(m_session, border);
    applyPicture();
}

/* A model is a power cycle with the new machine. */
void MainWindow::setModel(int model)
{
    zxsession_set_int(m_session, "machine", model);
    restartSession();
    toast(QStringLiteral("%1").arg(local(zx_machine_name(model))));
}

/* The card's button, tapped from the menu. */
void MainWindow::cardButtonTap()
{
    zxsession_card_button(m_session, 1);
    QTimer::singleShot(150, this, [this] { zxsession_card_button(m_session, 0); });
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, QStringLiteral("About FujiNet Go ZX Spectrum"),
        QStringLiteral("<b>FujiNet Go ZX Spectrum</b> %1<br><br>"
                       "The Sinclair ZX Spectrum, 16K to +3, with a FujiNet card in its edge connector.<br><br>"
                       "The Spectrum is emulated by <b>FUSE</b> 1.10.2 (the Free Unix Spectrum Emulator, "
                       "Philip Kendall and the FUSE team) over <b>libspectrum</b> 1.9.0, both GPL-2.0-or-later. "
                       "The Spectrum ROMs are included with the permission of Amstrad. The FujiNet "
                       "firmware and the card are by Thomas Cherryhomes and the FujiNet contributors "
                       "(GPL-3.0-or-later).<br><br>"
                       "Copyright &copy; 2026 Thomas Cherryhomes -- GPL-3.0-or-later<br>"
                       "<a href=\"https://fujinet.online/\">fujinet.online</a> &middot; "
                       "<a href=\"https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/issues\">"
                       "Report an issue</a>")
            .arg(QStringLiteral(ZX_VERSION_STRING)));
}

/* ---- picture, settings ----------------------------------------------------- */

void MainWindow::showSettings()
{
    const bool restart = SettingsDialog::run(this, m_session);
    applyPicture();
    syncMenus();
    m_display->widget()->setFocus();
    if (restart) restartSession();
}

void MainWindow::useSoftwareDisplay()
{
    if (dynamic_cast<SoftDisplayWidget *>(m_display)) return;
    auto *old = m_display->widget();
    auto *soft = new SoftDisplayWidget(m_session, centralWidget());
    m_display = soft;
    m_stack->replaceWidget(old, soft);
    delete old;   /* the GPU display, which stops its feed */
    applyPicture();
    soft->setFocus();
}

void MainWindow::applyPicture()
{
    const bool tv = zxsession_get_int(m_session, "aspect", 0) == 0;
    const bool smooth = zxsession_get_int(m_session, "smooth", 0) != 0;
    int num = 4, den = 3;
    zxsession_display_aspect(zxsession_get_int(m_session, "border", ZX_BORDER_FULL), tv ? 0 : 1, &num, &den);
    m_display->setAspect(num, den);
    m_display->setSmooth(smooth);
}

/* A machine option changed: a power cycle with the new settings (a full
 * restart when FujiNet, audio or the gamepads were switched). */
void MainWindow::restartSession()
{
    if (zxsession_restart(m_session) != 0)
        QMessageBox::warning(this, QStringLiteral("Restart failed"), local(zxsession_last_error(m_session)));
    else
        toast(QStringLiteral("Power cycled"));
    zxsession_set_key_mode(m_session, zxsession_get_int(m_session, "key_mode", ZX_KEYMODE_NATURAL));
    applyPicture();
    zxControllersRefresh();
    zxKeyboardRefresh();
    updateStatus();
    syncMenus();
}

void MainWindow::toggleControllers()
{
    zxControllersToggle(this, m_session);
}

void MainWindow::toggleKeyboard()
{
    zxKeyboardToggle(this, m_session);
}

/* ---- the timer ---------------------------------------------------------------- */

void MainWindow::tick()
{
    drainSysactions();
    if (++m_ticks % 3 == 0) pollGamepads();
    updateStatus();
    syncToolBar();
}

void MainWindow::drainSysactions()
{
    int sa;
    while (zxsession_sysaction_take(m_session, &sa)) runSysaction(sa);
}

/* The system actions the frontend's own windows must see (a power cycle
 * refreshes them, the debugger is a window); the rest the session does. */
void MainWindow::runSysaction(int sa)
{
    switch (sa) {
    case ZX_SYSACT_POWER_CYCLE:
        restartSession();
        break;
    case ZX_SYSACT_DEBUG_STOP:
        DebuggerWindow::showFor(this, m_session);
        break;
    case ZX_SYSACT_CARD_MODE:
        zxsession_sysaction(m_session, sa);
        toast(QStringLiteral("%1: power cycled").arg(local(zx_card_mode_name(zxsession_card_mode(m_session)))));
        zxControllersRefresh();
        applyPicture();
        syncMenus();
        break;
    default:
        zxsession_sysaction(m_session, sa);
        break;
    }
}

void MainWindow::pollGamepads()
{
    const unsigned gen = zxsession_gamepad_generation(m_session);
    if (gen == m_padGen) return;
    m_padGen = gen;
    char msg[160];
    if (zxsession_gamepad_last_event(m_session, msg, sizeof msg) > 0) toast(local(msg));
}

void MainWindow::updateStatus()
{
    const QString model = local(zx_machine_name(zxsession_get_int(m_session, "machine", ZX_MACHINE_48K)));
    QString text;
    bool on = false;
    if (!zxsession_is_running(m_session)) {
        text = QStringLiteral("%1 — stopped").arg(model);
    } else {
        char st[160] = "";
        zxsession_card_status(m_session, st, sizeof st);
        on = zxsession_card_link_up(m_session) == 1;
        text = QStringLiteral("%1 — %2").arg(model, local(st));
        if (zxsession_is_paused(m_session)) text = QStringLiteral("Paused — %1").arg(text);
    }
    if (m_status->text() != text) {
        m_status->setText(text);
        m_status->setToolTip(text);
    }
    m_dot->setStyleSheet(on ? QStringLiteral("color: %1;").arg(zxAccentTextColor(this).name())
                            : QStringLiteral("color: gray;"));
    m_dot->setToolTip(on ? QStringLiteral("The card's link to FujiNet is up")
                         : QStringLiteral("No link between the card and FujiNet"));

    m_mode->setText(zxsession_key_mode(m_session) == ZX_KEYMODE_POSITIONAL ? QStringLiteral("Positional")
                                                                            : QStringLiteral("Natural"));
    zx_tape_state ts;
    zxsession_tape_state(m_session, &ts);
    QString tape;
    if (ts.loaded) {
        tape = QStringLiteral("Tape: %1").arg(local(ts.name));
        if (ts.blocks > 0 && ts.block >= 0) tape += QStringLiteral(" %1/%2").arg(ts.block + 1).arg(ts.blocks);
        if (ts.playing) tape += QStringLiteral(" ▶");
    }
    m_tape->setText(tape);
    const int pend = zxsession_paste_pending(m_session);
    m_paste->setText(pend > 0 ? QStringLiteral("Pasting: %1 left").arg(pend) : QString());
}

/* ---- toasts ---------------------------------------------------------------- */

void MainWindow::toast(const QString &text)
{
    m_toast->setText(text);
    placeToast();
    m_toast->show();
    m_toast->raise();
    m_toastTimer.start(text.size() > 80 ? 6000 : 3500);
}

void MainWindow::placeToast()
{
    const QRect c = centralWidget()->geometry();
    /* one line if it fits, wrapped within the picture otherwise */
    const QMargins pad = m_toast->contentsMargins();
    const int w = qMin(m_toast->fontMetrics().horizontalAdvance(m_toast->text()) + pad.left() + pad.right() + 40,
                       qMin(600, c.width() - 32));
    m_toast->setFixedSize(w, m_toast->heightForWidth(w));
    m_toast->move(c.x() + (c.width() - m_toast->width()) / 2, c.bottom() - m_toast->height() - 16);
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    if (m_toast->isVisible()) placeToast();
}

/* ---- media, clipboard -------------------------------------------------------- */

void MainWindow::openFile()
{
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open"), QString(), allMediaFilter());
    if (!f.isEmpty()) loadMedia(f);
}

void MainWindow::saveSnapshot()
{
    QString selected;
    const QString f = QFileDialog::getSaveFileName(
        this, QStringLiteral("Save Snapshot"), QStringLiteral("snapshot.szx"),
        QStringLiteral("FUSE snapshot (*.szx);;Z80 snapshot (*.z80);;SNA snapshot (*.sna)"), &selected);
    if (f.isEmpty()) return;
    QString path = f;
    if (QFileInfo(path).suffix().isEmpty()) {
        /* the chosen filter's extension */
        path += selected.contains(QLatin1String("*.z80")) ? QStringLiteral(".z80")
              : selected.contains(QLatin1String("*.sna")) ? QStringLiteral(".sna") : QStringLiteral(".szx");
    }
    if (zxsession_save_snapshot(m_session, path.toLocal8Bit().constData()) != 0)
        warnWithHelp(this, QStringLiteral("Cannot save the snapshot"), local(zxsession_last_error(m_session)),
                     QStringLiteral("media"));
    else
        toast(QStringLiteral("Saved %1").arg(QFileInfo(path).fileName()));
}

void MainWindow::importToSd()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Import to SD"), QString(),
                                                            QStringLiteral("All files (*)"));
    int n = 0;
    QString first;
    for (const QString &f : files) {
        char dest[1024];
        if (zxsession_import_to_sd(m_session, f.toLocal8Bit().constData(), dest, sizeof dest) != 0) {
            warnWithHelp(this, QStringLiteral("Import failed"),
                         QStringLiteral("%1: %2").arg(QFileInfo(f).fileName(), local(zxsession_last_error(m_session))),
                         QStringLiteral("card"));
            continue;
        }
        if (!n++) first = QFileInfo(local(dest)).fileName();
    }
    if (n == 1)
        toast(QStringLiteral("%1 is on the SD host: mount it from CONFIG").arg(first));
    else if (n > 1)
        toast(QStringLiteral("%1 files are on the SD host: mount them from CONFIG").arg(n));
}

void MainWindow::openSdFolder()
{
    const QString dir = local(zxsession_sd_path(m_session));
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void MainWindow::insertTape()
{
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Insert Tape"), QString(),
                                                   filterFor(QStringLiteral("Tapes"), kTapeExts) +
                                                       QStringLiteral(";;All files (*)"));
    if (f.isEmpty()) return;
    if (zxsession_tape_insert(m_session, f.toLocal8Bit().constData()) != 0)
        warnWithHelp(this, QStringLiteral("Cannot insert the tape"), local(zxsession_last_error(m_session)),
                     QStringLiteral("media"));
    else
        toast(QStringLiteral("%1 is in the tape deck: Play, or LOAD \"\"").arg(QFileInfo(f).fileName()));
    updateStatus();
}

void MainWindow::insertDisk()
{
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Insert Disk"), QString(),
                                                   filterFor(QStringLiteral("+3 disks"), kDiskExts) +
                                                       QStringLiteral(";;All files (*)"));
    if (f.isEmpty()) return;
    if (zxsession_disk_insert(m_session, 0, f.toLocal8Bit().constData()) != 0)
        warnWithHelp(this, QStringLiteral("Cannot insert the disk"), local(zxsession_last_error(m_session)),
                     QStringLiteral("media"));
    else
        toast(QStringLiteral("%1 is in drive A").arg(QFileInfo(f).fileName()));
    syncMenus();
}

void MainWindow::pasteText()
{
    const QString text = QApplication::clipboard()->text();
    if (text.isEmpty()) {
        toast(QStringLiteral("The clipboard has no text"));
        return;
    }
    const int n = zxsession_paste(m_session, text.toUtf8().constData());
    toast(QStringLiteral("Typing %1 characters").arg(n));
    updateStatus();
}

/* A file from File > Open, a drop or the command line. */
void MainWindow::loadMedia(const QString &path)
{
    const QByteArray p = path.toLocal8Bit();
    const int kind = zxsession_media_kind(p.constData());
    if (kind != 0) {
        if (zxsession_open_file(m_session, p.constData()) != 0) {
            warnWithHelp(this, QStringLiteral("Cannot open the file"),
                         QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), local(zxsession_last_error(m_session))),
                         QStringLiteral("media"));
            return;
        }
        if (kind == 1) toast(QStringLiteral("Loading %1").arg(QFileInfo(path).fileName()));
        else if (kind == 2) toast(QStringLiteral("Snapshot %1 loaded").arg(QFileInfo(path).fileName()));
        else toast(QStringLiteral("%1 is in drive A").arg(QFileInfo(path).fileName()));
        zxControllersRefresh();
        zxKeyboardRefresh();
        applyPicture();
        syncMenus();
        updateStatus();
        return;
    }
    char dest[1024] = "";
    if (zxsession_import_to_sd(m_session, p.constData(), dest, sizeof dest) != 0) {
        warnWithHelp(this, QStringLiteral("Import failed"), local(zxsession_last_error(m_session)),
                     QStringLiteral("card"));
        return;
    }
    toast(QStringLiteral("%1 is on the SD host: mount it from CONFIG").arg(QFileInfo(local(dest)).fileName()));
}

void MainWindow::activateFor(const QString &path)
{
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
    if (!path.isEmpty()) loadMedia(path);
}

/* ---- keys, drops, focus ------------------------------------------------------------- */

/* One host key to the session: the key by position (the unshifted keysym from
 * the scan code), the character it typed, the modifiers and the repeat flag. */
void MainWindow::sendKey(QKeyEvent *e, bool down)
{
    const uint32_t ks = zxKeysymFromQt(e);
    if (!ks) { if (down) QMainWindow::keyPressEvent(e); else QMainWindow::keyReleaseEvent(e); return; }

    const int sa = zxsession_key_sysaction(m_session, ks);
    if (sa >= 0) {
        if (down) {
            if (!m_sysactDown[sa]) { m_sysactDown[sa] = true; runSysaction(sa); }
        } else {
            m_sysactDown[sa] = false;
            zxsession_sysaction_release(m_session, sa);
        }
        return;
    }
    if (!zxForwardKey(m_session, e, ks, down)) {
        if (down) QMainWindow::keyPressEvent(e); else QMainWindow::keyReleaseEvent(e);
    }
}

void MainWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F9) { if (!e->isAutoRepeat()) toggleControllers(); return; }
    if (e->key() == Qt::Key_F10) { if (!e->isAutoRepeat()) toggleKeyboard(); return; }
    if (e->key() == Qt::Key_F12) { if (!e->isAutoRepeat()) DebuggerWindow::toggleFor(this, m_session); return; }
    if (zxIsAppKey(e)) { QMainWindow::keyPressEvent(e); return; }
    sendKey(e, true);
}

void MainWindow::keyReleaseEvent(QKeyEvent *e)
{
    if (e->isAutoRepeat()) return;
    if (zxIsAppKey(e)) { QMainWindow::keyReleaseEvent(e); return; }
    sendKey(e, false);
}

bool MainWindow::event(QEvent *e)
{
    if (e->type() == QEvent::WindowDeactivate) {
        zxsession_release_all(m_session);
        for (int sa = 0; sa < ZX_SYSACT_COUNT; ++sa) {
            if (m_sysactDown[sa]) zxsession_sysaction_release(m_session, sa);
            m_sysactDown[sa] = false;
        }
    }
    return QMainWindow::event(e);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    const QList<QUrl> urls = e->mimeData()->urls();
    for (const QUrl &u : urls) {
        const QString path = u.toLocalFile();
        if (!path.isEmpty()) loadMedia(path);
    }
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    m_tick.stop();
    m_toastTimer.stop();
    QMainWindow::closeEvent(e);
}
