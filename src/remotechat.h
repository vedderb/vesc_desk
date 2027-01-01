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

#ifndef REMOTECHAT_H
#define REMOTECHAT_H

#include "agentchat.h"
#include "remotelink.h"
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUuid>

// A chat with an agent that runs on another computer. This one shows the same, and what the user does here is done there by SharedChat.
class RemoteChat : public AgentChat
{
    Q_OBJECT

public:
    enum Action : quint8 { Start, Open, AnswerChoice, AnswerForm, Skip, SetOption, Send, Stop, OpenLink, Delete, AskLimits, Accept };
    static constexpr qsizetype mostBytes = 32 << 20; // Of the files in one message
    static constexpr qsizetype mostInMessage = 60 << 20; // With the pictures. More would end the connection.

    RemoteChat(const QString &agent, const QString &folder, QObject *parent = nullptr);

    void take(MessageLink::Type type, const QByteArray &bytes);
    void connected(); // Also when it was before. What did not arrive there is sent again.

    bool isCopy() const override { return true; }
    void watch() override; // Until then only its state comes, and not what was said
    void start() override { act(Start); }
    void close() override {}
    void open(const QString &session) override { act(Open, session); }
    void deleteEarlier(const QStringList &sessions) override { act(Delete, sessions); }
    bool isAsking() const override { return mIsLoaded ? AgentChat::isAsking() : mAsks; }
    void answer(const QJsonValue &question, const QString &choice) override;
    void answer(const QJsonValue &question, const QJsonObject &fields) override;
    void skip(const QJsonValue &question) override;
    void setOption(const QString &id, const QString &value) override { act(SetOption, id, value); }
    void send(const ChatMessage &message) override;
    void stop() override { act(Stop); }
    void askLimits() override { act(AskLimits); }
    void accept(const QString &paidLogin) override { act(Accept, paidLogin); }
    void openLink(const QString &link) { act(OpenLink, link); }

signals:
    void wanted(MessageLink::Type type, const QByteArray &bytes); // To be sent there

private:
    struct Sent {
        QUuid id;
        ChatMessage message;
        QByteArray bytes;
    };

    template<typename... Values>
    void act(Action action, const Values &...values)
    {
        emit wanted(MessageLink::ChatAction, packMessage(quint8(action), packMessage(values...)));
    }
    void takeHead(const QByteArray &bytes);
    void takeEntries(const QByteArray &bytes);
    void takeQuestions(const QByteArray &bytes);
    void answered(const QJsonValue &question);

    bool mIsWatched = false; // The user looked at it
    bool mIsLoaded = false; // What was said is there
    bool mAsks = false;
    bool mIsKnown = false; // Its state came
    quint32 mConversation = 0;
    quint32 mAttentions = 0;
    QList<QJsonValue> mAnswered; // Here, while the other computer does not know it yet
    QList<Sent> mSent; // It is not known yet if they arrived
};

// Tells the windows on other computers about a chat that runs here, and does what the user does there
class SharedChat : public QObject
{
    Q_OBJECT

public:
    static SharedChat *of(AgentChat *chat); // The same one each time

    void add(MessageLink *link, const QString &tab, const QString &id); // Its state is told from now on
    void forget(MessageLink *link); // It gets everything again when it is added
    void watch(MessageLink *link); // And what is said. After add.
    QString act(MessageLink *link, const QByteArray &bytes); // The link that the user wants to open, or nothing

private:
    struct Window {
        QPointer<MessageLink> link;
        QString tab, id;
        bool sees = false;
        void send(MessageLink::Type type, const QByteArray &bytes, const QString &name = QString()) const;
    };

    explicit SharedChat(AgentChat *chat);
    void tell(); // What changed
    QByteArray head() const;
    QByteArray entries(int first, int count, bool isAll) const;
    QByteArray questions() const;
    void sendAll(const Window &window) const;
    bool take(const QByteArray &bytes, QUuid &id); // What the user wrote

    AgentChat *mChat;
    QList<Window> mWindows;
    QTimer mTimer;
    QByteArray mHead; // That was told last
    QSet<int> mChanged; // Entries
    bool mIsReplaced = false;
    bool mHasQuestions = false; // Others than before
    quint32 mConversation; // Another one each time that all of it is replaced
    quint32 mAttentions = 0;
    QSet<QUuid> mTaken; // They can come again after the connection was lost
};

#endif // REMOTECHAT_H
