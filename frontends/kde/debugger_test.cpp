/*
 * debugger_test -- the Debugger window (debugger/DebuggerWindow.cpp) laid out
 * and driven with synthetic events on the offscreen platform against a running
 * session (the FujiNet card on, FujiNet off). It checks what the window is
 * made of, which holds with the debugger engine behind it or with the layout
 * stub (tools/dev/make-debug-stub.py): the thirteen tabs and their Help
 * contexts, the toolbar, the Z80 register strip, the Memory tab's four spaces,
 * the Breakpoints tab's seven kinds, the BASIC tab, the Video tab's sections,
 * pop-out and dock, and F12.
 *
 * DBG_TEST_SHOTS=<dir> also grabs a PNG of each tab (DBG_TEST_LIGHT=1: in the
 * light scheme).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QGuiApplication>
#include <QKeyEvent>
#include <QTemporaryDir>
#include <QtTest>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyleHints>
#include <QTabWidget>
#include <QTableWidget>

#include "zxdebug.h"
#include "zxmemtools.h"
#include "zxsession.h"
#include "debugger/DebuggerWindow.h"

class DebuggerTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    zxsession *m_s = nullptr;
    zxdebug *m_d = nullptr;
    QMainWindow *m_win = nullptr;
    QTabWidget *m_tabs = nullptr;
    QString m_shots;

    QPushButton *button(const QString &textStart)
    {
        for (QPushButton *b : m_win->findChildren<QPushButton *>())
            if (b->text().startsWith(textStart)) return b;
        return nullptr;
    }
    QLineEdit *regEntry(const QString &tipStart)
    {
        for (QLineEdit *e : m_win->findChildren<QLineEdit *>())
            if (e->toolTip().startsWith(tipStart)) return e;
        return nullptr;
    }
    void shot(const QString &name)
    {
        if (!m_shots.isEmpty()) m_win->grab().save(m_shots + QLatin1Char('/') + name + QStringLiteral(".png"));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("SDL_AUDIODRIVER", "dummy");
        if (qEnvironmentVariableIsSet("DBG_TEST_SHOTS")) m_shots = qEnvironmentVariable("DBG_TEST_SHOTS");
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (qEnvironmentVariableIsSet("DBG_TEST_LIGHT"))
            QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
#endif
        zxsession_paths paths = {};
        const QByteArray dir = m_dir.path().toUtf8();
        paths.config_dir = dir.constData();
        paths.data_dir = dir.constData();
        paths.fujinet_lib = "";
        m_s = zxsession_new(&paths);
        QVERIFY(m_s);
        m_d = zxsession_debugger(m_s);
        /* null with the layout stub, which has no engine */

        zxsession_start_opts opts = {};
        zxsession_default_opts(m_s, &opts);
        opts.enable_fujinet = 0;
        opts.enable_audio = 0;
        opts.enable_gamepad = 0;
        QCOMPARE(zxsession_start(m_s, &opts), 0);

        /* the window opens on the tab ZXS_DEBUGGER_TAB names */
        qputenv("ZXS_DEBUGGER_TAB", "i/o");
        DebuggerWindow::showFor(nullptr, m_s);
        qunsetenv("ZXS_DEBUGGER_TAB");
        for (QWidget *w : QApplication::topLevelWidgets())
            if (w->objectName() == QLatin1String("debugger")) m_win = qobject_cast<QMainWindow *>(w);
        QVERIFY(m_win);
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
        m_tabs = m_win->findChild<QTabWidget *>();
        QVERIFY(m_tabs);
        QCOMPARE(m_tabs->currentIndex(), 5);
        m_tabs->setCurrentIndex(0);
    }

    void cleanupTestCase()
    {
        delete m_win;       /* detaches */
        if (m_s) {
            zxsession_stop(m_s);
            zxsession_free(m_s);
        }
    }

    void tabsAndHelp()
    {
        QStringList names;
        for (int i = 0; i < m_tabs->count(); ++i) names << m_tabs->tabText(i);
        QCOMPARE(names, (QStringList{ QStringLiteral("Console"), QStringLiteral("Disassembly"),
                                      QStringLiteral("Memory"), QStringLiteral("Breakpoints"),
                                      QStringLiteral("Watches"), QStringLiteral("Card && I/O"),
                                      QStringLiteral("Trace"), QStringLiteral("History"),
                                      QStringLiteral("Video"), QStringLiteral("Sound"),
                                      QStringLiteral("Symbols"), QStringLiteral("BASIC"),
                                      QStringLiteral("FujiNet") }));
        /* Help's context follows the tab: the names of the Help's debugger section */
        const char *const contexts[] = { "console", "disassembly", "memory", "breakpoints", "watches", "card",
                                         "trace", "history", "video", "sound", "symbols", "basic", "fujinet" };
        for (int i = 0; i < 13; ++i) {
            m_tabs->setCurrentIndex(i);
            QTest::qWait(30);
            QCOMPARE(m_win->property("zxHelpContext").toString(),
                     QStringLiteral("debugger/") + QLatin1String(contexts[i]));
            shot(QStringLiteral("tab%1").arg(i, 2, 10, QLatin1Char('0')));
        }
        m_tabs->setCurrentIndex(0);
    }

    /* With a real engine behind the window (not the layout stub): the machine
     * is stopped on attach, the Disassembly marks the PC, and a register edit
     * lands in the CPU. */
    void realEngine()
    {
        if (!m_d) QSKIP("the layout stub has no engine");
        QTRY_VERIFY_WITH_TIMEOUT(zxdebug_is_stopped(m_d), 3000);
        m_tabs->setCurrentIndex(1);
        QPlainTextEdit *dis = nullptr;
        for (QPlainTextEdit *v : m_tabs->widget(1)->findChildren<QPlainTextEdit *>()) dis = v;
        QVERIFY(dis);
        QTRY_VERIFY_WITH_TIMEOUT(dis->toPlainText().contains(QLatin1Char('>')), 3000);
        QLineEdit *a = regEntry(QStringLiteral("The accumulator"));
        QVERIFY(a);
        a->setText(QStringLiteral("5A"));
        QTest::keyClick(a, Qt::Key_Return);
        zxdebug_cpu c = {};
        QTRY_VERIFY_WITH_TIMEOUT((zxdebug_cpu_get(m_d, &c), (c.af >> 8) == 0x5A), 2000);
        m_tabs->setCurrentIndex(0);
    }

    void toolbar()
    {
        for (const char *label : { "Stop (F5)", "Run (F5)", "Step (F7)", "Step Over", "Step Out", "Run to Cursor",
                                   "Scanline+1", "Frame+1", "Clear Breakpoints", "Load Symbols", "Clear Symbols",
                                   "Save", "Pop Out" }) {
            if (!strcmp(label, "Stop (F5)") || !strcmp(label, "Run (F5)")) continue;
            QVERIFY2(button(QString::fromUtf8(label)), label);
        }
        QVERIFY(button(QStringLiteral("Run (F5)")) || button(QStringLiteral("Stop (F5)")));
    }

    void z80Registers()
    {
        for (const char *tip : { "The accumulator", "The flags register", "BC", "DE", "HL", "The IX", "The IY",
                                 "The stack pointer", "The instruction about to run", "The alternate AF",
                                 "The alternate BC", "The alternate DE", "The alternate HL", "The interrupt vector",
                                 "The refresh", "The interrupt mode" })
            QVERIFY2(regEntry(QString::fromUtf8(tip)), tip);
        QStringList boxes;
        for (QCheckBox *c : m_win->findChildren<QCheckBox *>()) boxes << c->text();
        for (const char *flag : { "S", "Z", "H", "P/V", "N", "C", "IFF1", "IFF2" })
            QVERIFY2(boxes.contains(QString::fromUtf8(flag)), flag);
    }

    void memorySpaces()
    {
        m_tabs->setCurrentIndex(2);
        QComboBox *space = nullptr;
        for (QComboBox *c : m_tabs->widget(2)->findChildren<QComboBox *>())
            if (c->itemText(0).startsWith(QLatin1String("CPU"))) space = c;
        QVERIFY(space);
        QCOMPARE(space->count(), 4);
        QCOMPARE(space->itemData(0).toInt(), (int)ZX_SPACE_CPU);
        QCOMPARE(space->itemData(1).toInt(), (int)ZX_SPACE_RAM);
        QCOMPARE(space->itemData(2).toInt(), (int)ZX_SPACE_ROM);
        QCOMPARE(space->itemData(3).toInt(), (int)ZX_SPACE_CARD);
        for (int i = 0; i < 4; ++i) {
            space->setCurrentIndex(i);
            QTest::qWait(30);
        }
        space->setCurrentIndex(0);
        m_tabs->setCurrentIndex(0);
    }

    void breakpointKinds()
    {
        m_tabs->setCurrentIndex(3);
        QComboBox *kind = nullptr;
        for (QComboBox *c : m_tabs->widget(3)->findChildren<QComboBox *>())
            if (c->itemText(0) == QLatin1String("Exec")) kind = c;
        QVERIFY(kind);
        QStringList kinds;
        for (int i = 0; i < kind->count(); ++i) kinds << kind->itemText(i);
        QCOMPARE(kinds, (QStringList{ QStringLiteral("Exec"), QStringLiteral("Read"), QStringLiteral("Write"),
                                      QStringLiteral("Access"), QStringLiteral("Port In"), QStringLiteral("Port Out"),
                                      QStringLiteral("BASIC line") }));
        m_tabs->setCurrentIndex(0);
    }

    void basicTab()
    {
        m_tabs->setCurrentIndex(11);
        QVERIFY(m_tabs->widget(11)->findChildren<QPlainTextEdit *>().size() >= 2);
        bool breakBox = false;
        for (QLineEdit *e : m_tabs->widget(11)->findChildren<QLineEdit *>())
            if (e->toolTip().contains(QLatin1String("interpreter reaches"))) breakBox = true;
        QVERIFY(breakBox);
        m_tabs->setCurrentIndex(0);
    }

    void videoSections()
    {
        m_tabs->setCurrentIndex(8);
        QTabWidget *sections = nullptr;
        for (QTabWidget *t : m_tabs->widget(8)->findChildren<QTabWidget *>())
            if (t->count() == 6) sections = t;
        QVERIFY(sections);
        QStringList names;
        for (int i = 0; i < 6; ++i) names << sections->tabText(i);
        /* the layout stub names no sections */
        if (!names[0].isEmpty())
            QCOMPARE(names, (QStringList{ QStringLiteral("Cell"), QStringLiteral("Registers"), QStringLiteral("Colours"),
                                          QStringLiteral("Rows"), QStringLiteral("Writes"), QStringLiteral("Timing") }));
        for (int i = 0; i < 6; ++i) {
            sections->setCurrentIndex(i);
            QTest::qWait(30);
        }
        m_tabs->setCurrentIndex(0);
    }

    void popOutAndDock()
    {
        QPushButton *pop = button(QStringLiteral("Pop Out"));
        QVERIFY(pop);
        m_tabs->setCurrentIndex(9);
        const int before = m_tabs->count();
        QTest::mouseClick(pop, Qt::LeftButton);
        QCOMPARE(m_tabs->count(), before - 1);
        for (QWidget *w : QApplication::topLevelWidgets())
            if (w->isVisible() && w->windowTitle().contains(QLatin1String("Sound"))) w->close();
        QCOMPARE(m_tabs->count(), before);
        m_tabs->setCurrentIndex(0);
    }

    void f12Hides()
    {
        QVERIFY(m_win->isVisible());
        QTest::keyClick(m_win, Qt::Key_F12);
        QVERIFY(!m_win->isVisible());
        DebuggerWindow::toggleFor(nullptr, m_s);
        QVERIFY(m_win->isVisible());
    }
};

QTEST_MAIN(DebuggerTest)
#include "debugger_test.moc"
