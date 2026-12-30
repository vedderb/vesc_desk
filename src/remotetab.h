/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of RepoWatch.

    RepoWatch is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    RepoWatch is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#ifndef REMOTETAB_H
#define REMOTETAB_H

#include "remotelink.h"
#include "tab.h"
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QTimer>

class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;
class Shell;
class TabBar;
class Terminal;

// The terminals of a RepoWatch that runs on another computer, see RemoteHost for its side. They run there and go on without this.
// SSH makes the connection. What it asks, such as for a password, is asked in a terminal of its own, and only SSH gets the answer.
class RemoteTab : public Tab
{
    Q_OBJECT

public:
    explicit RemoteTab(const QString &stateFile, QWidget *parent = nullptr);
    ~RemoteTab() override;

    static QString newState(const QString &address);
    static QString addressIn(const QString &stateFile); // Nothing when it is another kind of tab
    static bool isAddress(const QString &text); // Such as user@computer, or a name from the settings of SSH

    QString file() const override { return mFile; }
    QString title() const override { return mAddress; }
    QString place() const override { return tr("Terminals on %1").arg(mAddress); }
    void saveAll() override;
    void colorsChanged() override;

    void connectNow(bool canAsk); // Without that it only works with keys
    bool isConnected() const { return mLink; }
    Terminal *current() const; // None when nothing of the other computer is shown

protected:
    void focusInEvent(QFocusEvent *event) override;

private:
    void readStart(); // Until the program at the other end answers
    void handle(MessageLink::Type type, const QByteArray &bytes);
    void ended();
    void showState(const QString &text, bool canConnect);
    void setTerminals(const QList<RemoteTerminal> &terminals);
    void fillTabs();
    void select(int id);
    void showCurrent(bool byUser = false);
    void showHint();
    bool hasKeyboard() const; // And not only the last time that this tab was in front
    void giveKeyboard(QWidget *widget, bool now);
    Terminal *makeTerminal(int id);
    void removeTerminals();
    void step(int by);
    void add();

    QString mFile;
    QString mId; // For the other program, also when it connects again
    QString mAddress;
    TabBar *mPlaces; // The tabs of the other window, when there are several with terminals
    TabBar *mTabs;
    QToolButton *mAdd;
    QLabel *mState;
    QPushButton *mConnect;
    QStackedWidget *mStack;
    Terminal *mQuestions = nullptr; // Of SSH, and what went wrong
    Shell *mSsh = nullptr;
    MessageLink *mLink = nullptr; // While it is connected
    QByteArray mSaid; // By SSH
    QByteArray mStart;
    QString mError; // From the other program
    bool mCanAsk = false;
    QString mRun; // Of the program there. When it is another one the terminals have other numbers.

    QList<RemoteTerminal> mTerminals;
    QHash<int, Terminal *> mShown; // Those that were looked at
    QSet<int> mMarked; // Something happened in them
    int mCurrent = 0; // The number of the terminal, 0 for none
    QString mWantedPlace; // What was shown the last time
    int mWantedNumber = 0; // In it
    QTimer mRetryTimer;
    QTimer mAliveTimer;
    int mTries = 0;
};

#endif // REMOTETAB_H
