/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of VESC Desk.

    VESC Desk is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    VESC Desk is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#ifndef REMOTETAB_H
#define REMOTETAB_H

#include "computerload.h"
#include "loadpanel.h"
#include "programcopy.h"
#include "programwindows.h"
#include "xpra.h"
#include "remotelink.h"
#include "sharedtab.h"
#include "tab.h"
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

class LowerPanel;
class PageTab;
class QLabel;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QToolButton;
class RemoteSource;
class Shell;
class TabBar;
class Terminal;
class Workspace;

// The tabs with repositories and pages of a VESC Desk that runs on another computer, and the terminals, see RemoteHost for its side. All of it is
// there and goes on without this, and what is open is the same in both windows. Each of them has its own tab in front and its own sizes.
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
    bool isConnected() const { return mLink; }
    QString place() const override;
    QIcon icon() const override { return mLoad.icon(); }
    QString iconHelp() const override;
    void iconClicked(const QWidget *button) override; // Shows more about it
    void saveAll() override;
    bool mayClose() override; // Asks when something that was written did not get to the other computer
    bool mayEnd() override { return mayClose(); }
    void refresh() override;
    void colorsChanged() override;
    void zoomChanged() override;
    const Commands &commands() const override;
    QList<Commands::Entry> menu() const override;

    void connectNow(bool canAsk); // Without that it only works with keys
    Tab *front() const; // None until it is there
    Workspace *workspace() const; // When the one in front has repositories
    PageTab *page() const; // When it is one
    Terminal *current() const; // None when no terminal is shown
    void showTerminals(bool shown, bool byUser = true);

    Program program = Program::own();
    void updateProgram(); // The older one of the two, after a question

signals:
    void programReplaced(); // The one here

protected:
    void focusInEvent(QFocusEvent *event) override;

private:
    struct Place { // A tab there
        QString id, title, place, usualTitle = {};
        bool isPage = false;
        Workspace *workspace = nullptr; // When it was looked at
        PageTab *page = nullptr; // Or this one
        SharedTab *shared = nullptr;
        SharedPeer peer = {};
        bool isAsked = false; // In this connection
        bool isThere = false; // It came, so that the user can go on
        Tab *tab() const;
    };

    void readStart(); // Until the program at the other end answers
    QJsonObject request() const;
    void copyProgram(const QJsonObject &answer);
    void copyEnded(const QString &error, bool restarts = false, bool later = false); // Whether the other one does that now, or when it can
    void offerUpdate();
    void handle(MessageLink::Type type, const QByteArray &bytes);
    void removeLink();
    void removeSsh();
    void ended();
    void showState(const QString &text, bool canConnect);
    void setPlaces(const QList<RemotePlace> &places, const QString &front);
    void notice(const QString &text);
    Place *find(const QString &id);
    Workspace *workspaceIn(const QString &id); // Of that place, when it has one
    void showPlace(const QString &id, bool byUser = false);
    void openPlace(Place &place); // So that it comes
    void makeWorkspace(Place &place, const QVariantMap &state);
    void makePage(Place &place, const QVariantMap &state);
    void share(Place &place);
    void closePlace(const QString &id);
    void movePlaces(); // There as here
    void moveTerminals();
    void showPlaceMenu(const QPoint &pos);
    void showAddMenu();
    void open(const QString &path);
    void addFolder(); // To the tab that was made for it, when that is there
    void askAbout();
    void takeState(const QByteArray &bytes);
    void setTerminals(const QList<RemoteTerminal> &terminals);
    QList<RemoteTerminal> terminalsIn(const QString &tab) const;
    void setOrder(QList<RemoteTerminal> terminals); // Of those in the tab in front
    void pickTerminal(int at = -1); // When there is none in this tab, or the one that was there is gone
    void toggleTerminals();
    void fillTabs();
    void select(int id, bool byUser = true);
    void showCurrent(bool byUser = false);
    void askForTerminal(MessageLink::Type type, const QString &tab, const QString &repo, const QString &agent = QString(),
                        const QString &folder = QString()); // Or for another one beside the current one
    void showHint();
    bool hasKeyboard() const; // And not only the last time that this tab was in front
    void giveKeyboard(QWidget *widget, bool now);
    Terminal *makeTerminal(int id);
    void removeTerminals();
    void step(int by);
    void add();
    void closeTerminal(int index); // Asks when something runs in it
    void placeChats();
    void updateWindows(); // The button that tells what is missing for windows of programs
    void showWindowsHelp();
    void bringWindows(); // Of the terminals that are shown
    int programTextSize() const; // In percent, 0 for that of this computer
    void setProgramTextSize(int percent);
    void stepProgramTextSize(int step);
    void openInProgram(const QString &path);

    QString mFile;
    QString mId; // For the other program, also when it connects again
    QString mAddress;
    TabBar *mPlaceTabs;
    QToolButton *mAddPlace;
    TabBar *mTabs; // The terminals of the one in front
    QToolButton *mAdd;
    QToolButton *mOnePerRepo;
    QStringList mNotOnePerRepo; // Tabs where a repository has no terminal or several
    QSet<QString> mBrought; // The tabs where that was done. Not again when a connection was lost, as the user can be at the other one then.
    QToolButton *mHelp;
    QToolButton *mWindowsHelp; // When something is missing
    Commands mProgramCommands{this}; // For programs that have their windows here
    QAction *mProgramText;
    QTimer mProgramTextTimer; // The windows go away for a moment, which is only needed once for several steps
    QLabel *mState;
    QPushButton *mUpdate; // When one of the two programs is newer
    QPushButton *mConnect;
    QLabel *mSummary; // What runs in the terminals while they are hidden
    QStackedWidget *mAll; // All of it, or what SSH asks
    QStackedWidget *mWork; // The tabs
    QSplitter *mParts; // They and the terminals
    LowerPanel *mLower;
    QStackedWidget *mStack; // The terminals
    Terminal *mQuestions = nullptr; // Of SSH, and what went wrong
    Shell *mSsh = nullptr;
    MessageLink *mLink = nullptr; // While it is connected
    WindowClient *mWindows = nullptr; // The same
    Xpra *mXpra = nullptr; // Since it was connected for the first time
    QByteArray mSaid; // By SSH
    QByteArray mStart;
    QString mError; // From the other program
    bool mCanAsk = false;
    Program mOther; // The one there
    enum Copy { NoCopy, Get, Put } mCopy = NoCopy; // Of the program, instead of what is usual on a connection
    QPointer<QObject> mCopying; // While it goes on
    bool mIsReplaced = false; // The one here, which is used after a restart
    QString mRun; // Of the program there. When it is another one the terminals have other numbers.

    QTemporaryDir mFolder; // For what is open in the tabs. The other computer has it too.
    std::shared_ptr<RemoteSource> mSource;
    QList<Place> mPlaces;
    QList<RemotePlace> mBefore; // What can be opened again
    QString mMoved; // The tab that the user moves now
    int mMovedTerminal = 0; // The same
    QString mFolderToAdd, mFolderTab;
    QString mRenamed; // The tab whose name is edited
    QString mBrowsed; // The folder where the user chose something the last time
    QString mNotice; // For a while
    QTimer mNoticeTimer;
    QString mPlace; // The one in front
    QString mAskAbout, mAskIn; // The page, and the tab that has the agents
    int mFiles = 0; // In the folder
    bool mIsInTerminals = false; // Where the keyboard was last
    QPointer<QWidget> mAskedFrom; // Where the keyboard was when a terminal was asked for
    QList<RemoteTerminal> mTerminals;
    QHash<int, Terminal *> mShown; // Those that were looked at
    QSet<int> mMarked; // Something happened in them
    QHash<QString, int> mCurrent; // The terminal in each tab
    int mWantedNumber = 0; // The one that was shown in the first tab the last time
    QTimer mRetryTimer;
    QTimer mAliveTimer;
    void askAlive();
    ComputerLoad mLoad; // Of the other computer
    QList<LoadSample> mLoads; // Until now
    QElapsedTimer mLoadTime; // Of those
    QPointer<LoadPanel> mLoadPanel; // While it is open
    int mTries = 0;
};

#endif // REMOTETAB_H
