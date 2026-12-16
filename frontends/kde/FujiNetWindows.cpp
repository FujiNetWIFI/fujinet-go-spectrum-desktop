/*
 * FujiNetWindows -- see FujiNetWindows.h.
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "FujiNetWindows.h"

#include <QColor>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFont>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QShortcut>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "help/HelpWindow.h"

QColor zxAccentColor()
{
    return QColor((ZXSESSION_ACCENT_RGB >> 16) & 0xff,
                  (ZXSESSION_ACCENT_RGB >> 8) & 0xff,
                  ZXSESSION_ACCENT_RGB & 0xff);
}

QColor zxAccentDarkColor()
{
    return QColor((ZXSESSION_ACCENT_DARK_RGB >> 16) & 0xff,
                  (ZXSESSION_ACCENT_DARK_RGB >> 8) & 0xff,
                  ZXSESSION_ACCENT_DARK_RGB & 0xff);
}

QColor zxAccentInk()
{
    return QColor(0x04, 0x16, 0x1C);
}

QColor zxAccentTextColor(const QWidget *w)
{
    /* a light theme is one whose window background is light */
    if (w && w->palette().color(QPalette::Window).lightness() < 128) return zxAccentColor();
    return zxAccentDarkColor();
}

QString zxAccentFill()
{
    return QStringLiteral("background: %1; color: %2;").arg(zxAccentColor().name(), zxAccentInk().name());
}

void fujinet_log_show(QWidget *parent, zxsession *session)
{
    static QPointer<QWidget> win;
    if (win) {
        win->raise();
        win->activateWindow();
        return;
    }
    win = new QWidget(parent, Qt::Window);
    win->setAttribute(Qt::WA_DeleteOnClose);
    win->setWindowTitle(QStringLiteral("FujiNet Console Log"));
    win->resize(820, 560);

    auto *view = new QPlainTextEdit(win);
    view->setReadOnly(true);
    QFont mono = view->font();
    mono.setFamily(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::TypeWriter);
    view->setFont(mono);

    /* Help, and F1 for it */
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Help);
    buttons->setContentsMargins(8, 0, 8, 8);
    QWidget *w = win;
    QObject::connect(buttons, &QDialogButtonBox::helpRequested, w, [w] { zxHelpFor(w); });
    new QShortcut(QKeySequence(Qt::Key_F1), w, [w] { zxHelpFor(w); });
    win->setProperty("zxHelpContext", QStringLiteral("fujilog"));

    auto *layout = new QVBoxLayout(win);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(view);
    layout->addWidget(buttons);

    auto *timer = new QTimer(win);
    auto refresh = [view, session]() {
        static char buf[128 * 1024];
        static QByteArray last;
        const int n = zxsession_fujinet_copy_log(session, buf, sizeof(buf));
        /* nothing new: leave the document (and its relayout) alone */
        const QByteArray now = n > 0 ? QByteArray(buf) : QByteArray();
        if (now == last && view->document()->characterCount() > 1)
            return;
        last = now;
        const bool atEnd = view->verticalScrollBar()->value() ==
                           view->verticalScrollBar()->maximum();
        view->setPlainText(n > 0 ? QString::fromUtf8(buf)
                                 : QStringLiteral("(no FujiNet output yet)"));
        if (atEnd)
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
    };
    QObject::connect(timer, &QTimer::timeout, view, refresh);
    timer->start(1000);
    refresh();
    win->show();
}

void fujinet_config_show(QWidget *parent, zxsession *session)
{
    (void)parent;
    QDesktopServices::openUrl(QUrl(QString::fromUtf8(zxsession_fujinet_webui_url(session))));
}
