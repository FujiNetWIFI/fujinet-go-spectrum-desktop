/*
 * The debugger's chip tabs: Sound (the AY's registers and tones, the beeper,
 * and the sound writes) and Card & I/O (the keyboard's half-rows, port $FE,
 * the 128K's paging, the joysticks and the tape, the FujiNet card's window,
 * mailbox and SpectraNet sockets, the memory map and the port event log).
 *
 * Each is refreshed by the debugger window while it shows.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QWidget>

#include "zxdebug.h"

class KeyMatrixWidget;
class QLabel;
class QPlainTextEdit;

class SoundTab : public QWidget {
public:
    explicit SoundTab(zxdebug *debugger, QWidget *parent = nullptr);
    void refresh();

private:
    zxdebug *m_dbg;
    QLabel *m_sound = nullptr;
    QPlainTextEdit *m_writes = nullptr;
};

class CardIoTab : public QWidget {
public:
    explicit CardIoTab(zxdebug *debugger, QWidget *parent = nullptr);
    void refresh();

private:
    void refreshIo();
    void refreshCard();

    zxdebug *m_dbg;
    KeyMatrixWidget *m_matrix = nullptr;
    QLabel *m_regs = nullptr;
    QPlainTextEdit *m_text = nullptr;
    QPlainTextEdit *m_log = nullptr;
};
