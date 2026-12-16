/*
 * ChipTabs -- see ChipTabs.h.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ChipTabs.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QVBoxLayout>
#include <cstring>

#include "../FujiNetWindows.h"
#include "DebugUi.h"

using dbgui::hx;
using dbgui::yesNo;

namespace {

/* The memory map as the machine sees it now, a line a region. */
QString memoryMap(zxdebug *d)
{
    static zxdebug_region map[64];
    const int n = zxdebug_memory_map(d, map, 64);
    QString s = QStringLiteral("\nMemory map\n");
    for (int i = 0; i < n; ++i)
        s += QStringLiteral("  $%1-$%2  %3%4  %5\n").arg(hx(map[i].low, 4), hx(map[i].high, 4),
                 map[i].readable ? QStringLiteral("r") : QStringLiteral("-"),
                 map[i].writable ? QStringLiteral("w") : QStringLiteral("-"), QString::fromUtf8(map[i].name));
    return s;
}

} // namespace

/* ---- the keyboard matrix ------------------------------------------------------------- */

/* The 8 half-rows as the ULA scans them: a held key lit in the accent, the
 * rows the last keyboard read selected (a 0 in the high byte's bit) marked. */
class KeyMatrixWidget : public QWidget {
public:
    KeyMatrixWidget() { setFixedSize(kHead + ZX_KEY_COLS * kW + 2, kTitleH + ZX_KEY_ROWS * kH + 2); }
    void set(const uint8_t matrix[8], uint8_t select)
    {
        if (!memcmp(matrix, m_matrix, 8) && select == m_select) return;
        memcpy(m_matrix, matrix, 8);
        m_select = select;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        QFont f = font();
        f.setPointSizeF(qMax(7.0, f.pointSizeF() * 0.8));
        p.setFont(f);
        p.setPen(palette().color(QPalette::Text));
        for (int c = 0; c < ZX_KEY_COLS; ++c)
            p.drawText(QRect(kHead + c * kW, 0, kW, kTitleH), Qt::AlignCenter, QStringLiteral("col %1").arg(c));
        for (int r = 0; r < ZX_KEY_ROWS; ++r) {
            const bool sel = !((m_select >> r) & 1);
            p.setPen(palette().color(QPalette::Text));
            p.drawText(QRect(0, kTitleH + r * kH, kHead - 2, kH - 2), Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1row %2").arg(sel ? QStringLiteral("► ") : QString()).arg(r));
            for (int c = 0; c < ZX_KEY_COLS; ++c) {
                const QRect cell(kHead + c * kW, kTitleH + r * kH, kW - 3, kH - 2);
                const char *name = zx_key_name(r, c);
                const bool on = (m_matrix[r] >> c) & 1u;
                p.setPen(palette().color(QPalette::Mid));
                p.setBrush(on ? zxAccentColor() : (name ? palette().color(QPalette::Base) : palette().color(QPalette::Window)));
                p.drawRoundedRect(cell, 3, 3);
                if (!name) continue;
                p.setPen(on ? zxAccentInk() : palette().color(QPalette::Text));
                p.drawText(cell, Qt::AlignCenter, QString::fromUtf8(name));
            }
        }
    }

private:
    static constexpr int kW = 100, kH = 22, kTitleH = 18, kHead = 76;
    uint8_t m_matrix[8] = {};
    uint8_t m_select = 0xFF;
};

/* ---- Sound ----------------------------------------------------------------------------- */

SoundTab::SoundTab(zxdebug *debugger, QWidget *parent) : QWidget(parent), m_dbg(debugger)
{
    auto *v = new QVBoxLayout(this);
    m_sound = new QLabel;
    m_sound->setFont(dbgui::monoFont(m_sound->font()));
    m_sound->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_sound);
    v->addWidget(dbgui::dimLabel(QStringLiteral("The beeper is bit 4 of port $FE; the AY (128K and later) is selected "
                                                "through $FFFD and written through $BFFD. Tone = clock / (16 x "
                                                "period).")));
    auto *head = new QHBoxLayout;
    head->addWidget(dbgui::titleLabel(QStringLiteral("Sound writes: $FE, $FFFD, $BFFD")), 1);
    auto *clear = new QPushButton(QStringLiteral("Clear"));
    connect(clear, &QPushButton::clicked, this, [this] {
        zxdebug_io_events_clear(m_dbg);
        refresh();
    });
    head->addWidget(clear);
    v->addLayout(head);
    m_writes = dbgui::monoView();
    v->addWidget(m_writes, 1);
}

namespace {

/* The port a write to `port` reaches: 0 not a sound port, 1 the ULA, 2 the AY's select, 3 its data. */
int soundPort(uint16_t port)
{
    if ((port & 1) == 0) return 1;
    if ((port & 0xC002) == 0xC000) return 2;
    if ((port & 0xC002) == 0x8000) return 3;
    return 0;
}

} // namespace

void SoundTab::refresh()
{
    zxdebug_io io = {};
    zxdebug_io_get(m_dbg, &io);
    QString t;
    t += QStringLiteral("Beeper  %1   MIC %2   %3 samples since power-on\n")
             .arg(io.beeper ? QStringLiteral("high") : QStringLiteral("low"),
                  (io.port_fe & 8) ? QStringLiteral("high") : QStringLiteral("low"))
             .arg((qulonglong)io.audio_samples);
    if (io.has_ay) {
        t += QStringLiteral("\nAY      selected R%1\n").arg(io.ay_select & 15);
        for (int row = 0; row < 2; ++row) {
            t += QStringLiteral("        ");
            for (int i = 0; i < 8; ++i) t += QStringLiteral("R%1 ").arg(row * 8 + i, -3);
            t += QStringLiteral("\n        ");
            for (int i = 0; i < 8; ++i) t += QStringLiteral("$%1 ").arg(hx(io.ay[row * 8 + i], 2));
            t += QLatin1Char('\n');
        }
        static const char *const ch[3] = { "A", "B", "C" };
        t += QStringLiteral("\nTones   ");
        for (int i = 0; i < 3; ++i)
            t += QStringLiteral("%1 %2   ").arg(QString::fromLatin1(ch[i]),
                     io.ay_tone_hz[i] > 0 ? QStringLiteral("%1 Hz").arg(io.ay_tone_hz[i]) : QStringLiteral("off"));
        t += QStringLiteral("noise %1\n").arg(io.ay_noise_hz > 0 ? QStringLiteral("%1 Hz").arg(io.ay_noise_hz)
                                                                  : QStringLiteral("off"));
    } else {
        t += QStringLiteral("\nNo AY on this model (the 128K, +2, +2A and +3 have one).\n");
    }
    m_sound->setText(t.trimmed());

    static zxdebug_io_event ev[300];
    const int ne = zxdebug_io_events(m_dbg, ev, 300);
    QString text;
    for (int i = 0; i < ne; ++i) {
        if (!ev[i].is_write) continue;
        const int kind = soundPort(ev[i].port);
        if (!kind) continue;
        text += QStringLiteral("frame %1  PC $%2  %3 <- $%4\n").arg(ev[i].frame, 5).arg(
                    hx(ev[i].pc, 4),
                    kind == 1 ? QStringLiteral("$FE  ") : kind == 2 ? QStringLiteral("$FFFD") : QStringLiteral("$BFFD"),
                    hx(ev[i].value, 2));
    }
    if (text.isEmpty()) text = QStringLiteral("(no sound writes since the debugger attached)\n");
    dbgui::setText(m_writes, text, dbgui::atEnd(m_writes));
}

/* ---- Card & I/O ------------------------------------------------------------------------- */

CardIoTab::CardIoTab(zxdebug *debugger, QWidget *parent) : QWidget(parent), m_dbg(debugger)
{
    auto *root = new QVBoxLayout(this);

    /* the matrix and the registers on top, in a box that scrolls sideways
     * rather than widen the window */
    auto *top = new QWidget;
    auto *th = new QHBoxLayout(top);
    auto *keys = new QGroupBox(QStringLiteral("Keyboard (port $FE)"));
    auto *kv = new QVBoxLayout(keys);
    m_matrix = new KeyMatrixWidget;
    kv->addWidget(m_matrix);
    kv->addWidget(dbgui::dimLabel(QStringLiteral("Lit: held. A half-row is selected by a 0 in its bit of the port's high "
                                                 "byte (►); a held key reads as a 0 in its column.")));
    th->addWidget(keys);

    auto *regs = new QGroupBox(QStringLiteral("Registers"));
    auto *rv = new QVBoxLayout(regs);
    m_regs = new QLabel;
    m_regs->setFont(dbgui::monoFont(m_regs->font()));
    m_regs->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rv->addWidget(m_regs);
    rv->addStretch(1);
    th->addWidget(regs);
    th->addStretch(1);
    auto *topScroll = new QScrollArea;
    topScroll->setWidget(top);
    topScroll->setWidgetResizable(true);
    topScroll->setFrameShape(QFrame::NoFrame);
    topScroll->setFixedHeight(top->sizeHint().height() + topScroll->horizontalScrollBar()->sizeHint().height() + 4);
    root->addWidget(topScroll);

    /* the card and the memory map, the I/O log */
    auto *split = new QSplitter(Qt::Horizontal);
    m_text = dbgui::monoView();
    split->addWidget(m_text);

    auto *logBox = new QWidget;
    auto *lv = new QVBoxLayout(logBox);
    lv->setContentsMargins(0, 0, 0, 0);
    auto *head = new QHBoxLayout;
    head->addWidget(dbgui::titleLabel(QStringLiteral("I/O log: port accesses ($FE, paging, AY, card, Kempston, $FB)")), 1);
    auto *clear = new QPushButton(QStringLiteral("Clear"));
    connect(clear, &QPushButton::clicked, this, [this] {
        zxdebug_io_events_clear(m_dbg);
        refresh();
    });
    head->addWidget(clear);
    lv->addLayout(head);
    m_log = dbgui::monoView();
    lv->addWidget(m_log, 1);
    split->addWidget(logBox);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setChildrenCollapsible(false);
    root->addWidget(split, 1);
}

void CardIoTab::refresh()
{
    refreshIo();
    refreshCard();
}

void CardIoTab::refreshIo()
{
    zxdebug_io io = {};
    zxdebug_io_get(m_dbg, &io);

    m_matrix->set(io.matrix, io.last_fe_high);

    QString p;
    p += QStringLiteral("Port $FE   $%1   border %2  MIC %3  EAR %4\n").arg(hx(io.port_fe, 2)).arg(io.port_fe & 7)
             .arg((io.port_fe >> 3) & 1).arg((io.port_fe >> 4) & 1);
    p += QStringLiteral("Last keyboard read high byte  $%1\n").arg(hx(io.last_fe_high, 2));
    if (zx_machine_is_128k(io.machine)) {
        p += QStringLiteral("\nPaging   $7FFD $%1   RAM bank %2 at $C000   ROM %3   %4\n")
                 .arg(hx(io.port_7ffd, 2)).arg(io.ram_bank).arg(io.rom)
                 .arg(io.paging_locked ? QStringLiteral("locked") : QStringLiteral("unlocked"));
        if (io.machine == ZX_MACHINE_PLUS2A || io.machine == ZX_MACHINE_PLUS3)
            p += QStringLiteral("         $1FFD $%1   %2   disk motor %3\n").arg(hx(io.port_1ffd, 2))
                     .arg(io.special_paging ? QStringLiteral("special (all RAM) paging") : QStringLiteral("normal paging"),
                          io.disk_motor ? QStringLiteral("on") : QStringLiteral("off"));
    }
    p += QStringLiteral("\nJoysticks  Kempston $%1 (%2)   1: %3   2: %4\n").arg(hx(io.kempston, 2),
             QStringLiteral("000FUDLR"), QString::fromUtf8(zx_joytype_name(io.joy_type[0])),
             QString::fromUtf8(zx_joytype_name(io.joy_type[1])));
    if (io.tape_loaded)
        p += QStringLiteral("Tape       %1, block %2 of %3   traps %4   fast load %5\n")
                 .arg(io.tape_playing ? QStringLiteral("playing") : QStringLiteral("stopped"))
                 .arg(io.tape_block + 1).arg(io.tape_blocks)
                 .arg(yesNo(io.tape_traps), yesNo(io.fastload));
    else
        p += QStringLiteral("Tape       none   traps %1   fast load %2\n").arg(yesNo(io.tape_traps), yesNo(io.fastload));
    m_regs->setText(p.trimmed());

    static zxdebug_io_event ioe[300];
    const int n = zxdebug_io_events(m_dbg, ioe, 300);
    QString t;
    for (int i = 0; i < n; ++i)
        t += QStringLiteral("frame %1  PC $%2  %3 $%4 %5 $%6\n").arg(ioe[i].frame, 5).arg(hx(ioe[i].pc, 4),
                 ioe[i].is_write ? QStringLiteral("OUT") : QStringLiteral("IN "), hx(ioe[i].port, 4),
                 ioe[i].is_write ? QStringLiteral("<-") : QStringLiteral("->"), hx(ioe[i].value, 2));
    if (!n) t = QStringLiteral("(no port accesses since the debugger attached)\n");
    dbgui::setText(m_log, t, dbgui::atEnd(m_log));
}

void CardIoTab::refreshCard()
{
    zxdebug_card c = {};
    char info[256] = "";
    zxdebug_card_get(m_dbg, &c);
    zxdebug_card_info(m_dbg, info, sizeof info);
    QString t = QString::fromUtf8(info) + QStringLiteral("\n\n");
    if (!c.present) {
        dbgui::setText(m_text, t + QStringLiteral("(no FujiNet card)\n") + memoryMap(m_dbg));
        return;
    }
    t += QStringLiteral("Mode           %1%2\n").arg(QString::fromUtf8(zx_card_mode_name(c.mode)),
                                                    c.cartridge ? QStringLiteral(" (a staged cartridge is the ROM)") : QString());
    t += QStringLiteral("Link           %1   window %2   NMI %3   all-RAM %4\n").arg(c.link_up ? "up" : "down")
             .arg(c.paged ? "in" : "out", c.nmi_pending ? "pending" : "idle", yesNo(c.all_ram));
    t += QStringLiteral("Slots          %1 %2 %3 %4   (4K pages in $0000-$3FFF)\n").arg(hx(c.slot_page[0], 2), hx(c.slot_page[1], 2),
             hx(c.slot_page[2], 2), hx(c.slot_page[3], 2));
    t += QStringLiteral("Settings       $%1   %% statements %2   ZX Printer %3   Kempston %4   joystick $%5\n")
             .arg(hx(c.settings, 2), yesNo(c.rst8_on), yesNo(c.zxprinter_on), yesNo(c.kempston_on), hx(c.joystick, 2));
    t += QStringLiteral("Thinks it is   %1   48 BASIC in place %2\n")
             .arg(c.model == 1 ? "a 48K" : c.model == 2 ? "a 128K" : c.model == 3 ? "a +3" : "?", yesNo(c.basic48));
    t += QStringLiteral("\nMailbox        ack %1  status $%2  error $%3  boot state %4  boot %5%%\n").arg(c.ackseq)
             .arg(hx(c.status, 2), hx(c.err, 2)).arg(c.boot_state).arg(c.boot_pct);
    if (c.mode == ZX_CARD_SPECTRANET) {
        t += QStringLiteral("\nSpectraNet     trap %1 at $%2\n").arg(c.sn_trap_on ? "on" : "off", hx(c.sn_trap_addr, 4));
        for (int i = 0; i < 4; ++i)
            t += QStringLiteral("  socket %1    SR $%2   port %3   %4 bytes waiting\n").arg(i).arg(hx(c.sn_sock_sr[i], 2))
                     .arg(c.sn_sock_port[i]).arg(c.sn_sock_rx[i]);
    }
    dbgui::setText(m_text, t + memoryMap(m_dbg));
}
