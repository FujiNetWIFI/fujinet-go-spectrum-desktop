/*
 * The main window.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QLabel>
#include <QMainWindow>
#include <QTimer>
#include <functional>

#include "zxsession.h"

class DisplayView;
class QAbstractButton;
class QAction;
class QActionGroup;
class QBoxLayout;
class QFrame;
class QMenu;
class QToolButton;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(zxsession *session, QWidget *parent = nullptr);

    /* Starts the session with the saved settings: FujiNet first, then the
     * machine. */
    void start();
    /* A dropped (or command-line) file: a tape, snapshot or disk goes to the
     * machine, anything else is copied to FujiNet's SD folder. */
    void loadMedia(const QString &path);
    /* A second launch hands over to this window: raise it, and open what it
     * was asked to. */
    void activateFor(const QString &path);

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    bool event(QEvent *e) override;

private:
    void buildMenus();
    void buildToolBar();
    void syncMenus();
    void syncToolBar();
    void tick();
    void updateStatus();
    void drainSysactions();
    void runSysaction(int sa);
    void pollGamepads();
    void toast(const QString &text);
    void placeToast();
    void sendKey(QKeyEvent *e, bool down);

    void openFile();
    void saveSnapshot();
    void importToSd();
    void openSdFolder();
    void insertTape();
    void insertDisk();
    void pasteText();
    void setKeyMode(int mode);
    void setBorder(int border);
    void setModel(int model);
    void setCardMode(int mode);
    void cardButtonTap();
    void toggleControllers();
    void toggleKeyboard();
    void useSoftwareDisplay();
    void applyPicture();
    void showSettings();
    void restartSession();
    void showAbout();
    void openAtLaunch();

    zxsession *m_session;
    DisplayView *m_display = nullptr;
    QBoxLayout *m_stack = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_dot = nullptr;
    QLabel *m_mode = nullptr, *m_tape = nullptr, *m_paste = nullptr;
    QLabel *m_toast = nullptr;
    QTimer m_toastTimer;
    QTimer m_tick;
    int m_ticks = 0;

    QToolButton *m_segFuji = nullptr, *m_segSpectra = nullptr, *m_nmi = nullptr;
    QAction *m_pauseAction = nullptr;
    QAction *m_typingAction = nullptr, *m_positionalAction = nullptr;
    QAction *m_cancelPasteAction = nullptr;
    QAction *m_modelActions[ZX_MACHINE_COUNT] = {};
    QAction *m_cardActions[ZX_CARD_MODE_COUNT] = {};
    QAction *m_borderActions[ZX_BORDER_COUNT] = {};
    QAction *m_rst8Action = nullptr, *m_printerAction = nullptr, *m_kempstonAction = nullptr;
    QAction *m_tapePlayAction = nullptr, *m_tapeRewindAction = nullptr, *m_tapeEjectAction = nullptr;
    QMenu *m_diskMenu = nullptr;
    QAction *m_diskEjectAction = nullptr;
    unsigned m_padGen = 0;
    bool m_sysactDown[ZX_SYSACT_COUNT] = {};
};
