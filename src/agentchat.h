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

#ifndef AGENTCHAT_H
#define AGENTCHAT_H

#include "jsonrpc.h"
#include "tokencost.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QList>

// What the user sends
struct ChatMessage {
    struct Picture {
        QImage image;
        QString path = {}; // Empty when it was pasted
    };
    QString text;
    QList<Picture> pictures = {};
    QStringList files = {}; // Their paths. The agent reads them itself.
    int number = 0;
    int turn = 0; // The one that the agent got it in while it worked

    bool isEmpty() const { return text.trimmed().isEmpty() && pictures.isEmpty() && files.isEmpty(); }
};

// A conversation with a coding agent. The agent runs as a program of its own, and another small program, the adapter, translates
// between it and the Agent Client Protocol, which is the same for all agents: https://agentclientprotocol.com
// The agent has its own login and settings, which nothing here reads or changes.
// RemoteChat is a copy of one that runs on another computer.
class AgentChat : public QObject
{
    Q_OBJECT

public:
    // One of those that are known, such as "claude"
    AgentChat(const QString &agent, const QString &folder, const QString &tab, QObject *parent = nullptr);
    ~AgentChat() override;

    static QString nameOf(const QString &agent); // "Claude". Empty when it is not known.

    enum State {
        Stopped, // Not started yet
        Missing, // There is no adapter
        Starting,
        Idle, // The user can write
        Working,
        LoggedOut,
        Failed,
        CanCost // Nothing is sent until accept(), see Billing
    };
    State state() const { return mState; }
    QString problem() const { return mProblem; } // When it failed
    QString agent() const { return mAgent; }
    QString name() const { return nameOf(mAgent); }
    QString folder() const { return mFolder; }
    QString title() const { return mTitle; } // From the agent

    virtual bool isCopy() const { return false; }
    virtual void watch(); // It is seen from now on, which starts it
    virtual void start(); // Goes on with the session when there is one
    virtual void close(); // Before this is deleted, when several are
    QString session() const { return mEntries.isEmpty() ? mWanted : mSession; } // To go on with. Empty when nothing was said.
    void setSession(const QString &id) { mWanted = id; } // Before start

    // Earlier conversations in the same folder, the latest first
    struct Earlier {
        QString id, title;
        QDateTime time;
        bool operator==(const Earlier &) const = default;
    };
    const QList<Earlier> &earlier() const { return mEarlier; }
    virtual void open(const QString &session); // Instead of this one. Empty for a new one.
    const QStringList &deletable() const { return mDeletable; } // Not those that are open somewhere or from the desktop app
    virtual void deleteEarlier(const QStringList &sessions); // For good

    struct Change {
        QString path;
        QString before, now; // The part of the file that is different, or all of it

        bool operator==(const Change &) const = default;
    };
    struct Thumbnail { // A conversation can have very many of them
        QImage image; // Smaller than it was
        QSize size; // That it had
        bool operator==(const Thumbnail &) const = default;
    };
    struct Entry {
        enum Kind { User, Agent, Thought, Step, Info };
        Kind kind;
        QString id = {};
        QString text = {}; // Markdown from the agent, and the title of a step
        QList<Thumbnail> pictures = {};
        QStringList files = {};

        // Of a step
        QString type = {}; // read, edit, delete, move, search, execute, think, fetch, switch_mode or other
        QString status = {}; // pending, in_progress, completed, failed or cancelled
        QString path = {}; // The file that it is about
        int line = 0;
        bool isThere = false; // The file, on the other computer
        QString command = {}; // All of it, as the title can be shorter
        QJsonObject arguments = {}; // What the tool was given
        QString output = {}; // Markdown
        QList<Change> changes = {};

        bool isDone() const;
        bool operator==(const Entry &) const = default;
    };
    const QList<Entry> &entries() const { return mEntries; }

    // What the agent wants to know before it goes on
    struct Choice {
        QString value, name, about;
        bool operator==(const Choice &) const = default;
    };
    struct Question {
        struct Field {
            enum Type { One, Several, Text, Number, Switch };
            QString name, title, about;
            Type type = Text;
            QList<Choice> choices = {};
        };
        QJsonValue id;
        bool isPermission = false; // Or else a form, which can also be without fields
        QString step = {}; // The ID of the step that it is about
        QString text = {};
        QList<Choice> choices = {}; // To allow it or not, where about is the kind such as allow_once
        QList<Field> fields = {}; // Of the form
        QString key = {}; // The ID is used again when the agent is started again, and this one never
    };
    const QList<Question> &questions() const { return mQuestions; }
    virtual bool isAsking() const { return !mQuestions.isEmpty(); }
    virtual void answer(const QJsonValue &question, const QString &choice);
    virtual void answer(const QJsonValue &question, const QJsonObject &fields);
    virtual void skip(const QJsonValue &question); // A form

    // What can be chosen, such as the model
    struct Option {
        QString id, name, about, category, value;
        QList<Choice> choices;
        bool operator==(const Option &) const = default;
    };
    const QList<Option> &options() const { return mOptions; }
    virtual void setOption(const QString &id, const QString &value);

    struct Task {
        QString text, status; // pending, in_progress or completed
        bool operator==(const Task &) const = default;
    };
    const QList<Task> &plan() const { return mPlan; }
    const QList<Choice> &commands() const { return mCommands; } // That can be written after a slash
    double contextUsed() const { return mContextUsed; } // The part of what the agent can keep in mind, or 0 when it is not known

    // How much of what the account can use is used. Empty when it has no limits or the agent does not tell them.
    struct Limit {
        QString name;
        double percent = 0;
        QDateTime resets = {};
        qint64 seconds = 0; // From one time that it starts to the next
        bool operator==(const Limit &) const = default;
    };
    const QList<Limit> &limits() const { return mLimits; }

    // If it can cost something apart from the plan
    struct Billing {
        enum Extra : quint8 { NotKnown, Off, On }; // Extra usage goes on after a limit, and is paid for apart from the plan
        QString paidLogin = {}; // Such as "Anthropic API key (ANTHROPIC_API_KEY)". Empty when the login is a plan.
        Extra extra = NotKnown;
        bool canCost() const { return !paidLogin.isEmpty() || extra == On; }
        bool operator==(const Billing &) const = default;
    };
    const Billing &billing() const { return mBilling; }
    virtual void accept(const QString &paidLogin); // The one that the user saw. For all chats here, until this program ends.

    const TokenCost &cost() const { return mCost; } // Of all conversations on the computer where it runs
    virtual void askLimits(); // And the cost. Other programs use the same account.

    qint64 workedMs() const { return mWorked.isValid() ? mWorkedBefore + mWorked.elapsed() : 0; } // On what it does now

    bool takesPictures() const { return mTakesPictures; }
    virtual void send(const ChatMessage &message); // Also while it works
    const QList<ChatMessage> &waiting() const { return mWaiting; } // That the agent did not read yet
    virtual void stop(); // What it works on

signals:
    void stateChanged();
    void entryAdded();
    void entryChanged(int index);
    void replaced(); // All of it
    void commandsChanged();
    void questionsChanged();
    void optionsChanged();
    void planChanged();
    void waitingChanged();
    void limitsChanged(); // Or the cost or billing
    void attention(); // It is done or wants something
    void refused(const ChatMessage &message, const QString &reason); // It was not sent

protected: // For a copy
    State mState = Stopped;
    QString mProblem;
    QString mTitle;
    bool mTakesPictures = false;
    QList<Entry> mEntries;
    QList<Question> mQuestions;
    QList<Option> mOptions;
    QList<Task> mPlan;
    QList<Choice> mCommands;
    QList<Earlier> mEarlier;
    QStringList mDeletable;
    QList<ChatMessage> mWaiting;
    double mContextUsed = 0;
    QList<Limit> mLimits;
    Billing mBilling;
    TokenCost mCost;
    QElapsedTimer mWorked;
    qint64 mWorkedBefore = 0;

private:
    void setState(State state, const QString &problem = QString());
    void openSession();
    void opened(const QJsonObject &result, const QJsonObject &error);
    void readEarlier();
    void goOn(); // With what waits
    bool mustAccept() const;
    void checkBilling(); // It changed or was accepted
    void sendNow(const ChatMessage &message);
    void passOn(const ChatMessage &message); // While it works
    void showRead(); // Those that it got while it worked are in the conversation now
    bool isReading(const QString &answer) const; // When this comes from the agent
    void endTurn(); // What it did not finish is over
    void cancel(const Question &question);
    void request(const QJsonValue &id, const QString &method, const QJsonObject &params);
    void update(const QJsonObject &update);
    void addText(Entry::Kind kind, const QJsonObject &update);
    void updateStep(const QJsonObject &update);
    void add(const Entry &entry);
    void removeRepeated(); // What the user wrote and could not be sent is in the conversation once for each try
    void readOptions(const QJsonObject &from);
    void readModes(const QJsonObject &modes);
    void askQuota(bool isOpening = false);
    void readLogin(const QJsonObject &status);
    void readLimits(const QJsonObject &quota);
    void removeQuestion(const QJsonValue &id);

    JsonRpc mRpc;
    QString mAgent, mFolder, mTab;
    QString mWanted; // The session to go on with
    QString mSession; // The one that is open
    bool mIsReady = false; // The program runs and told what it can
    bool mLoading = false; // The agent repeats an earlier conversation
    bool mStopping = false;
    int mTurn = 0, mLastNumber = 0;
    bool mStepEnded = false; // Since the last message was passed on
    QString mAnswer; // That the agent was writing then
    bool mCanLoad = false, mCanList = false, mCanClose = false, mCanDelete = false, mTakesGuide = false, mCanPassOn = false, mTellsLimits = false;
    bool mIsCounting = false; // The cost
    bool mHasModes = false; // The mode is not one of the options of the agent, but set in the older way
};

QByteArray packedPicture(const QImage &image, bool &isPhoto); // As it is sent, which can be smaller

#endif // AGENTCHAT_H
