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

#include "agentchat.h"
#include "agentclient.h"
#include "codingagents.h"
#include "dialogs.h"
#include "shell.h"
#include "tools.h"
#include "version.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

constexpr int protocol = 1;
constexpr int notLoggedIn = -32000;
constexpr qsizetype longestOutput = 20000; // Of a step
constexpr int thumbnailSide = 480; // Twice or three times what is shown, for screens with many pixels
constexpr int widestPicture = 2000; // More is made smaller by the agents too
constexpr qsizetype largestPicture = 3 * 1024 * 1024;

QList<AgentChat *> chats; // All that there are

QSet<QString> sessionsInUse()
{
    QSet<QString> sessions = openSessions();
    for (const AgentChat *chat : std::as_const(chats)) { // Also those that are not started again yet
        sessions.insert(chat->session());
    }
    return sessions;
}

QString cut(const QString &text, qsizetype most)
{
    return text.size() > most ? text.left(most) + u"\n…"_s : text;
}

AgentChat::Thumbnail thumbnail(const QImage &image)
{
    const bool isLarge = qMax(image.width(), image.height()) > thumbnailSide;
    return {isLarge ? image.scaled(thumbnailSide, thumbnailSide, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image, image.size()};
}

AgentChat::Thumbnail pictureIn(const QJsonObject &block)
{
    return thumbnail(QImage::fromData(QByteArray::fromBase64(block.value("data"_L1).toString().toLatin1())));
}

QString errorText(const QJsonObject &error)
{
    const QString more = error.value("data"_L1)["details"_L1].toString();
    return error.value("message"_L1).toString() + (more.isEmpty() ? QString() : u": "_s + more);
}

QJsonObject blockOf(const ChatMessage::Picture &picture)
{
    bool isPhoto = false;
    const QByteArray data = packedPicture(picture.image, isPhoto);
    QJsonObject block{{u"type"_s, u"image"_s}, {u"mimeType"_s, isPhoto ? u"image/jpeg"_s : u"image/png"_s}, {u"data"_s, QString::fromLatin1(data.toBase64())}};
    if (!picture.path.isEmpty()) {
        block.insert("uri"_L1, QUrl::fromLocalFile(picture.path).toString(QUrl::FullyEncoded));
    }
    return block;
}

QJsonObject blockOf(const QString &path)
{
    const QFileInfo info(path);
    QJsonObject block{{u"type"_s, u"resource_link"_s}, {u"uri"_s, QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)}, {u"name"_s, info.fileName()}};
    if (info.isFile()) {
        block.insert("mimeType"_L1, QMimeDatabase().mimeTypeForFile(info).name());
        block.insert("size"_L1, info.size());
    }
    return block;
}

QJsonArray blocksOf(const ChatMessage &message)
{
    QJsonArray blocks;
    if (!message.text.trimmed().isEmpty()) {
        blocks.append(QJsonObject{{u"type"_s, u"text"_s}, {u"text"_s, message.text.trimmed()}});
    }
    for (const ChatMessage::Picture &picture : message.pictures) {
        blocks.append(blockOf(picture));
    }
    for (const QString &file : message.files) {
        blocks.append(blockOf(file));
    }
    return blocks;
}

AgentChat::Entry entryOf(const ChatMessage &message)
{
    AgentChat::Entry entry{AgentChat::Entry::User};
    entry.text = message.text.trimmed();
    entry.files = message.files;
    for (const ChatMessage::Picture &picture : message.pictures) {
        entry.pictures.append(thumbnail(picture.image));
    }
    return entry;
}

// Those of a form are oneOf with a const and a title, or only an enum
QList<AgentChat::Choice> choicesIn(const QJsonObject &schema)
{
    QList<AgentChat::Choice> choices;
    for (const QLatin1StringView name : {"oneOf"_L1, "anyOf"_L1}) {
        for (const QJsonValue &one : schema.value(name).toArray()) {
            const QString value = one["const"_L1].toString();
            choices.append({value, visibleText(one["title"_L1].toString(value)), visibleText(one["description"_L1].toString())});
        }
    }
    for (const QJsonValue &one : schema.value("enum"_L1).toArray()) {
        choices.append({one.toString(), visibleText(one.toString()), QString()});
    }
    return choices;
}

} // namespace

QByteArray packedPicture(const QImage &picture, bool &isPhoto)
{
    QImage image = picture;
    isPhoto = false;
    if (qMax(image.width(), image.height()) > widestPicture) {
        image = image.scaled(widestPicture, widestPicture, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    if (data.size() > largestPicture) { // A photo
        buffer.seek(0);
        data.clear();
        image.save(&buffer, "JPG", 85);
        isPhoto = true;
    }
    return data;
}

bool AgentChat::Entry::isDone() const
{
    return status != "pending"_L1 && status != "in_progress"_L1;
}

QString AgentChat::nameOf(const QString &agent)
{
    return tools::agent(agent).name;
}

AgentChat::AgentChat(const QString &agent, const QString &folder, const QString &tab, QObject *parent)
    : QObject(parent), mAgent(agent), mFolder(folder), mTab(tab)
{
    chats.append(this);
    connect(&mRpc, &JsonRpc::requested, this, &AgentChat::request);
    connect(&mRpc, &JsonRpc::notified, this, [this](const QString &method, const QJsonObject &params) {
        if (method == "session/update"_L1 && params.value("sessionId"_L1).toString() == mSession) {
            update(params.value("update"_L1).toObject());
        } else if (method == "$/cancel_request"_L1) { // It does not need the answer any more
            removeQuestion(params.value("requestId"_L1));
        } else if (method == "quota/status_update"_L1) {
            readLimits(params);
        } else if (method == "auth/status_update"_L1) {
            readLogin(params);
        }
    });
    connect(&mRpc, &JsonRpc::ended, this, [this](const QString &reason) {
        mStopping = false;
        mQuestions.clear();
        emit questionsChanged();
        endTurn();
        if (mLoading) {
            mLoading = false;
            emit replaced(); // What was read until then
        }
        const bool wasReady = mIsReady;
        mIsReady = false;
        if (wasReady || mState != Failed) { // Or it is known what was wrong
            setState(Failed, tr("%1 ended: %2").arg(name(), reason));
        }
    });
}

AgentChat::~AgentChat()
{
    chats.removeOne(this);
    mRpc.disconnect(this);
}

void AgentChat::close()
{
    mRpc.disconnect(this);
    mRpc.close();
}

void AgentChat::setState(State state, const QString &problem)
{
    if (state != Working) {
        mWorked.invalidate();
    } else if (mState != Working) {
        mWorked.start();
    }
    mState = state;
    mProblem = visibleText(problem);
    emit stateChanged();
}

// ---- The session ----

void AgentChat::watch()
{
    if (mState == Stopped) {
        start();
    }
}

void AgentChat::start()
{
    if (!mEntries.isEmpty()) {
        mWanted = mSession; // It ended before
    }
    if (mIsReady) { // It was not logged in, or that conversation can not go on
        if (mState == LoggedOut || mState == Failed) {
            setState(Starting);
            openSession();
        }
        return;
    }
    mRpc.stop(); // One that did not get ready
    const tools::Agent agent = tools::agent(mAgent);
    const QString adapter = tools::adapterFile(agent);
    if (adapter.isEmpty()) {
        setState(Missing);
        return;
    }
    setState(Starting);
    QProcessEnvironment environment = shellEnvironment();
    environment.insert(u"VESC_DESK_TAB"_s, mTab); // See runAgentCommand()
    const QString program = tools::programFile(agent);
    if (!program.isEmpty() && !environment.contains(agent.variable)) {
        environment.insert(agent.variable, program); // Instead of one that comes with the adapter
    }
    mRpc.start(adapter, environment, mFolder);
    const QJsonObject capabilities{{u"elicitation"_s, QJsonObject{{u"form"_s, QJsonObject()}}}, {u"session"_s, QJsonObject{{u"notices"_s, QJsonObject()}}}};
    const QJsonObject client{{u"name"_s, QStringLiteral(PROGRAM_NAME)}, {u"title"_s, QStringLiteral(APP_NAME)}, {u"version"_s, QString::fromUtf8(buildVersion())}};
    mRpc.call(u"initialize"_s, {{u"protocolVersion"_s, protocol}, {u"clientCapabilities"_s, capabilities}, {u"clientInfo"_s, client}},
              [this](const QJsonObject &result, const QJsonObject &error) {
        if (!error.isEmpty() || result.value("protocolVersion"_L1).toInt() != protocol) {
            setState(Failed, error.isEmpty() ? tr("The adapter for %1 speaks another version of the protocol").arg(name()) : errorText(error));
            mRpc.close();
            return;
        }
        mIsReady = true;
        const QJsonObject can = result.value("agentCapabilities"_L1).toObject();
        const QJsonObject sessions = can.value("sessionCapabilities"_L1).toObject();
        mCanLoad = can.value("loadSession"_L1).toBool();
        mCanList = sessions.value("list"_L1).isObject();
        mCanClose = sessions.value("close"_L1).isObject();
        mCanDelete = sessions.value("delete"_L1).isObject();
        mTakesGuide = sessions.value("systemPrompt"_L1).isObject();
        mCanPassOn = result.value("_meta"_L1)["steering"_L1]["supported"_L1].toBool();
        mTellsLimits = can.value("quota"_L1).isObject();
        mTakesPictures = can.value("promptCapabilities"_L1)["image"_L1].toBool();
        openSession();
    });
}

void AgentChat::openSession()
{
    mEntries.clear();
    mQuestions.clear();
    mPlan.clear();
    mOptions.clear();
    mHasModes = false;
    mTitle.clear();
    mContextUsed = 0;
    mLoading = !mWanted.isEmpty() && mCanLoad;
    mSession = mLoading ? mWanted : QString();
    emit replaced();
    emit questionsChanged();
    emit planChanged();
    QJsonObject params{{u"cwd"_s, mFolder}, {u"mcpServers"_s, QJsonArray()}};
    if (mTakesGuide) {
        params.insert("systemPrompt"_L1, QJsonObject{{u"mode"_s, u"append"_s},
                                                     {u"content"_s, QJsonArray{QJsonObject{{u"type"_s, u"text"_s}, {u"text"_s, guideText(true)}}}}});
    }
    if (mLoading) {
        params.insert("sessionId"_L1, mSession);
    }
    mRpc.call(mLoading ? u"session/load"_s : u"session/new"_s, params, [this](const QJsonObject &result, const QJsonObject &error) { opened(result, error); });
}

void AgentChat::opened(const QJsonObject &result, const QJsonObject &error)
{
    const bool wasLoading = mLoading;
    mLoading = false;
    if (!error.isEmpty()) {
        const bool login = error.value("code"_L1).toInt() == notLoggedIn;
        const QString text = errorText(error);
        emit replaced(); // What was read until then
        setState(login ? LoggedOut : Failed, wasLoading && !login ? tr("The conversation can not go on here: %1").arg(text) : text);
        return;
    }
    if (!wasLoading) {
        mSession = result.value("sessionId"_L1).toString();
    }
    mWanted.clear();
    readOptions(result);
    readModes(result.value("modes"_L1).toObject());
    endTurn(); // It can have been ended in the middle of one
    if (wasLoading) {
        removeRepeated();
    }
    emit replaced();
    if (mWaiting.isEmpty() && mEntries.isEmpty()) {
        readEarlier();
    }
    if (mTellsLimits) {
        askQuota(true); // Nothing is sent before it is known if it can cost something
    } else {
        goOn();
    }
}

void AgentChat::goOn()
{
    if (mustAccept()) {
        setState(CanCost);
    } else if (!mWaiting.isEmpty()) {
        const ChatMessage next = mWaiting.takeFirst();
        emit waitingChanged();
        sendNow(next);
    } else {
        setState(Idle);
    }
}

void AgentChat::readEarlier()
{
    if (!mCanList || !mCanLoad) {
        return;
    }
    mRpc.call(u"session/list"_s, {{u"cwd"_s, mFolder}}, [this](const QJsonObject &result, const QJsonObject &) {
        constexpr int longestTitle = 120;
        mEarlier.clear();
        mDeletable.clear();
        for (const QJsonValue &one : result.value("sessions"_L1).toArray()) {
            const QString id = one["sessionId"_L1].toString();
            if (id != mSession && QDir(one["cwd"_L1].toString()) == QDir(mFolder)) {
                mEarlier.append({id, visibleText(one["title"_L1].toString()).simplified().left(longestTitle), QDateTime::fromString(one["updatedAt"_L1].toString(), Qt::ISODate).toLocalTime()});
            }
        }
        std::stable_sort(mEarlier.begin(), mEarlier.end(), [](const Earlier &a, const Earlier &b) { return a.time > b.time; });
        const QSet<QString> open = sessionsInUse();
        for (const Earlier &one : std::as_const(mEarlier)) {
            if (mCanDelete && !open.contains(one.id) && !canBeFromClaudeApp(one.id)) {
                mDeletable.append(one.id);
            }
        }
        emit replaced();
    });
}

void AgentChat::deleteEarlier(const QStringList &sessions)
{
    const QSet<QString> open = sessionsInUse(); // They can be opened since the list was read, and the agent does not look at that
    auto left = std::make_shared<int>(0);
    for (const QString &session : std::as_const(mDeletable)) {
        if (sessions.contains(session) && !open.contains(session)) {
            ++*left;
            mRpc.call(u"session/delete"_s, {{u"sessionId"_s, session}}, [this, left](const QJsonObject &, const QJsonObject &) {
                if (--*left > 0) {
                    return;
                }
                for (AgentChat *chat : std::as_const(chats)) {
                    if (chat->mFolder == mFolder && chat->mState == Idle && chat->mEntries.isEmpty()) {
                        chat->readEarlier();
                    }
                }
            });
        }
    }
}

void AgentChat::open(const QString &session)
{
    if (mState == Working || mState == Starting) {
        return;
    }
    mWaiting.clear(); // They were for the one that was open
    emit waitingChanged();
    if (mIsReady && mCanClose && !mSession.isEmpty()) {
        mRpc.call(u"session/close"_s, {{u"sessionId"_s, mSession}}, {});
    }
    mWanted = session;
    if (mIsReady) {
        setState(Starting);
        openSession();
    } else {
        mEntries.clear(); // Not the one that was open
        start();
    }
}

// ---- What the user does ----

void AgentChat::send(const ChatMessage &message)
{
    if (message.isEmpty() || (mState != Idle && mState != Working)) {
        return;
    } else if (mState == Idle) {
        sendNow(message);
    } else {
        mWaiting.append(message);
        mWaiting.last().number = ++mLastNumber;
        emit waitingChanged();
        if (mCanPassOn && !mStopping && !mustAccept() && !message.text.trimmed().startsWith(u'/')) { // Commands are for when it is done
            passOn(mWaiting.last());
        }
    }
}

// The agent reads it after the step that it is at. It does not say when, and forgets the message when it is stopped before that.
// So it stays in mWaiting until something comes that was written after it was read, and is sent in the normal way if that never comes.
void AgentChat::passOn(const ChatMessage &message)
{
    mStepEnded = false;
    const bool isWriting = mEntries.last().kind == Entry::Agent || mEntries.last().kind == Entry::Thought;
    mAnswer = isWriting ? mEntries.last().id : QString();
    const QJsonObject meta{{u"steering"_s, QJsonObject{{u"idleBehavior"_s, u"promptRequired"_s}}}}; // Not taken when it just got done
    mRpc.call(u"_session/steering"_s, {{u"sessionId"_s, mSession}, {u"prompt"_s, blocksOf(message)}, {u"_meta"_s, meta}},
              [this, number = message.number, turn = mTurn](const QJsonObject &result, const QJsonObject &) {
        for (ChatMessage &waiting : mWaiting) {
            if (waiting.number == number && result.value("outcome"_L1).toString() == "injected"_L1) {
                waiting.turn = turn;
            }
        }
    });
}

bool AgentChat::isReading(const QString &answer) const
{
    const bool isAtStep = std::any_of(mEntries.cbegin(), mEntries.cend(), [](const Entry &entry) { return entry.kind == Entry::Step && !entry.isDone(); });
    return !isAtStep && (mStepEnded || (!answer.isEmpty() && !mAnswer.isEmpty() && answer != mAnswer));
}

void AgentChat::showRead()
{
    QList<ChatMessage> left;
    for (const ChatMessage &message : std::as_const(mWaiting)) {
        if (message.turn == mTurn) {
            add(entryOf(message));
        } else {
            left.append(message);
        }
    }
    if (left.size() != mWaiting.size()) {
        mWaiting = left;
        emit waitingChanged();
    }
}

void AgentChat::sendNow(const ChatMessage &message)
{
    const qsizetype before = mEntries.size();
    add(entryOf(message));
    mTurn++;
    mStopping = false;
    mWorked.start(); // Also when it was working on the one before
    setState(Working);
    mRpc.call(u"session/prompt"_s, {{u"sessionId"_s, mSession}, {u"prompt"_s, blocksOf(message)}}, [this, message, before](const QJsonObject &result, const QJsonObject &error) {
        const QString reason = result.value("stopReason"_L1).toString();
        const bool isStopped = mStopping;
        mStopping = false;
        if (error.isEmpty() && !isStopped) {
            showRead();
        }
        endTurn();
        if (error.value("code"_L1).toInt() == notLoggedIn) {
            mWanted = mSession; // Which has the message, also when it is the only one and this program is closed before there is a login
            if (mEntries.size() == before + 1) { // Nothing was done yet, so it is sent when there is a login, and comes back then
                mWaiting.prepend(message);
                mEntries.removeLast();
                emit replaced();
                emit waitingChanged();
            } else {
                add({Entry::Info, {}, tr("The login ended while it was working. Write that it should go on when you are logged in again.")});
            }
            setState(LoggedOut);
            return;
        } else if (!error.isEmpty() && !isStopped) {
            add({Entry::Info, {}, visibleText(errorText(error))});
        } else if (isStopped || reason == "cancelled"_L1) {
            add({Entry::Info, {}, tr("Stopped")});
        } else if (reason == "refusal"_L1) {
            add({Entry::Info, {}, tr("%1 does not go on with this").arg(name())});
        } else if (reason.startsWith("max_"_L1)) {
            add({Entry::Info, {}, tr("It came to the limit for one answer. Write that it should go on if it did not finish.")});
        }
        goOn();
        if (mState != Working) {
            emit attention();
        }
    });
}

void AgentChat::endTurn()
{
    for (qsizetype i = 0; i < mEntries.size(); i++) {
        if (mEntries[i].kind == Entry::Step && !mEntries[i].isDone()) {
            mEntries[i].status = u"cancelled"_s;
            emit entryChanged(int(i));
        }
    }
}

void AgentChat::cancel(const Question &question)
{
    mRpc.reply(question.id, question.isPermission ? QJsonObject{{u"outcome"_s, QJsonObject{{u"outcome"_s, u"cancelled"_s}}}}
                                                  : QJsonObject{{u"action"_s, u"cancel"_s}});
}

void AgentChat::stop()
{
    if (mState != Working) {
        return;
    }
    mStopping = true;
    const QList<Question> open = mQuestions;
    mQuestions = {};
    for (const Question &question : open) {
        cancel(question);
    }
    mRpc.notify(u"session/cancel"_s, {{u"sessionId"_s, mSession}});
    emit questionsChanged();
    emit stateChanged();
}

void AgentChat::removeQuestion(const QJsonValue &id)
{
    mQuestions.removeIf([&](const Question &question) { return question.id == id; });
    emit questionsChanged();
}

void AgentChat::answer(const QJsonValue &question, const QString &choice)
{
    mRpc.reply(question, {{u"outcome"_s, QJsonObject{{u"outcome"_s, u"selected"_s}, {u"optionId"_s, choice}}}});
    removeQuestion(question);
}

void AgentChat::answer(const QJsonValue &question, const QJsonObject &fields)
{
    mRpc.reply(question, {{u"action"_s, u"accept"_s}, {u"content"_s, fields}});
    removeQuestion(question);
}

void AgentChat::skip(const QJsonValue &question)
{
    mRpc.reply(question, {{u"action"_s, u"decline"_s}});
    removeQuestion(question);
}

void AgentChat::setOption(const QString &id, const QString &value)
{
    const auto done = [this](const QJsonObject &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            add({Entry::Info, {}, visibleText(error.value("message"_L1).toString())});
        }
        readOptions(result);
        emit optionsChanged(); // Also when it stays as it was
    };
    if (mHasModes && id == "mode"_L1) {
        mRpc.call(u"session/set_mode"_s, {{u"sessionId"_s, mSession}, {u"modeId"_s, value}}, [this, value, done](const QJsonObject &result, const QJsonObject &error) {
            if (error.isEmpty()) {
                readModes({{u"currentModeId"_s, value}});
            }
            done(result, error);
        });
    } else {
        mRpc.call(u"session/set_config_option"_s, {{u"sessionId"_s, mSession}, {u"configId"_s, id}, {u"value"_s, value}}, done);
    }
}

// ---- What the agent does ----

void AgentChat::request(const QJsonValue &id, const QString &method, const QJsonObject &params)
{
    Question question{id};
    if (method == "session/request_permission"_L1) {
        const QJsonObject step = params.value("toolCall"_L1).toObject();
        question.isPermission = true;
        question.step = step.value("toolCallId"_L1).toString();
        updateStep(step);
        for (const QJsonValue &option : params.value("options"_L1).toArray()) {
            question.choices.append({option["optionId"_L1].toString(), visibleText(option["name"_L1].toString()), option["kind"_L1].toString()});
        }
    } else if (method == "elicitation/create"_L1 && params.value("mode"_L1).toString(u"form"_s) == "form"_L1) {
        question.step = params.value("toolCallId"_L1).toString();
        question.text = visibleText(params.value("message"_L1).toString());
        const QJsonObject fields = params.value("requestedSchema"_L1)["properties"_L1].toObject();
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            const QJsonObject schema = it->toObject();
            const QString type = schema.value("type"_L1).toString();
            Question::Field field{it.key(), visibleText(schema.value("title"_L1).toString(it.key())), visibleText(schema.value("description"_L1).toString())};
            field.choices = choicesIn(type == "array"_L1 ? schema.value("items"_L1).toObject() : schema);
            field.type = type == "array"_L1 ? Question::Field::Several : !field.choices.isEmpty() ? Question::Field::One
                         : type == "boolean"_L1 ? Question::Field::Switch : type == "number"_L1 || type == "integer"_L1 ? Question::Field::Number
                         : Question::Field::Text;
            question.fields.append(field);
        }
    } else {
        mRpc.refuse(id, u"Not supported"_s);
        return;
    }
    if (mStopping) { // It was on its way
        cancel(question);
        return;
    }
    question.key = QUuid::createUuid().toString(QUuid::Id128);
    mQuestions.append(question);
    emit questionsChanged();
    emit attention();
}

void AgentChat::add(const Entry &entry)
{
    mEntries.append(entry);
    if (!mLoading) {
        emit entryAdded();
    }
}

void AgentChat::removeRepeated()
{
    const auto isSame = [](const Entry &one, const Entry &other) {
        return one.kind == Entry::User && other.kind == Entry::User && one.text == other.text && one.files == other.files
               && std::equal(one.pictures.cbegin(), one.pictures.cend(), other.pictures.cbegin(), other.pictures.cend(),
                             [](const Thumbnail &a, const Thumbnail &b) { return a.size == b.size; });
    };
    for (qsizetype i = mEntries.size() - 1; i > 0; i--) {
        if (isSame(mEntries[i], mEntries[i - 1])) {
            mEntries.removeAt(i);
        }
    }
    if (!mWaiting.isEmpty() && !mEntries.isEmpty()) {
        const ChatMessage &next = mWaiting.first();
        Entry entry = mEntries.last();
        const bool hasPictures = entry.pictures.size() == next.pictures.size(); // They can be smaller than they were
        entry.text = next.text.trimmed();
        entry.files = next.files;
        if (hasPictures && isSame(mEntries.last(), entry)) {
            mEntries.removeLast(); // It is sent again now
        }
    }
}

void AgentChat::update(const QJsonObject &update)
{
    const QString kind = update.value("sessionUpdate"_L1).toString();
    const bool isText = kind == "agent_message_chunk"_L1 || kind == "agent_thought_chunk"_L1;
    if (!mLoading && !mWaiting.isEmpty() && (isText || kind == "tool_call"_L1)) {
        const QString answer = update.value("messageId"_L1).toString();
        if (isReading(answer)) {
            showRead();
        } else if (mAnswer.isEmpty()) {
            mAnswer = answer;
        }
    }
    if (kind == "agent_message_chunk"_L1) {
        addText(Entry::Agent, update);
    } else if (kind == "agent_thought_chunk"_L1) {
        addText(Entry::Thought, update);
    } else if (kind == "user_message_chunk"_L1) {
        if (mLoading && update.value("content"_L1)["text"_L1].toString().startsWith("[Request interrupted by user"_L1)) { // By Claude Code
            add({Entry::Info, {}, tr("Stopped")});
        } else if (mLoading) { // What is written here is there already
            addText(Entry::User, update);
        }
    } else if (kind == "tool_call"_L1 || kind == "tool_call_update"_L1) {
        updateStep(update);
    } else if (kind == "plan"_L1) {
        mPlan.clear();
        const QJsonObject plan = update.value("plan"_L1).isObject() ? update.value("plan"_L1).toObject() : update;
        for (const QJsonValue &entry : plan.value("entries"_L1).toArray()) {
            mPlan.append({visibleText(entry["content"_L1].toString()).simplified(), entry["status"_L1].toString()});
        }
        emit planChanged();
    } else if (kind == "available_commands_update"_L1) {
        mCommands.clear();
        for (const QJsonValue &command : update.value("availableCommands"_L1).toArray()) {
            mCommands.append({command["name"_L1].toString(), visibleText(command["name"_L1].toString()), visibleText(command["description"_L1].toString()).simplified()});
        }
        emit commandsChanged();
    } else if (kind == "config_option_update"_L1) {
        readOptions(update);
        emit optionsChanged();
    } else if (kind == "current_mode_update"_L1) {
        readModes(update);
        emit optionsChanged();
    } else if (kind == "session_info_update"_L1) {
        if (update.value("title"_L1).isString()) {
            mTitle = visibleText(update.value("title"_L1).toString()).simplified();
            emit stateChanged();
        }
    } else if (kind == "usage_update"_L1) {
        const double size = update.value("size"_L1).toDouble();
        mContextUsed = size > 0 ? update.value("used"_L1).toDouble() / size : 0;
        if (!mLoading) {
            emit stateChanged();
        }
    } else if (kind == "notice"_L1) {
        const QString text = update.value("description"_L1).toString();
        add({Entry::Info, {}, visibleText(update.value("title"_L1).toString() + (text.isEmpty() ? QString() : u": "_s + text))});
    }
}

// Messages come in parts
void AgentChat::addText(Entry::Kind kind, const QJsonObject &update)
{
    const QJsonObject block = update.value("content"_L1).toObject();
    const QString type = block.value("type"_L1).toString();
    const QString id = update.value("messageId"_L1).toString();
    const bool goesOn = !mEntries.isEmpty() && mEntries.last().kind == kind && mEntries.last().id == id;
    Entry entry = goesOn ? mEntries.takeLast() : Entry{kind, id};
    // How Claude Code keeps an attached file
    static const QRegularExpression attached(u"^\\[@[^\\]]*\\]\\((file://\\S+)\\)\\s*$"_s);
    const QString text = type == "text"_L1 ? block.value("text"_L1).toString() : QString();
    const auto match = attached.match(text);
    if (kind == Entry::User && match.hasMatch()) {
        entry.files.append(QUrl(match.captured(1)).toLocalFile());
    } else if (type == "text"_L1) {
        entry.text += text;
    } else if (type == "image"_L1) {
        entry.pictures.append(pictureIn(block));
    } else if (type == "resource_link"_L1 || type == "resource"_L1) {
        const QUrl url(type == "resource"_L1 ? block.value("resource"_L1)["uri"_L1].toString() : block.value("uri"_L1).toString());
        entry.files.append(url.isLocalFile() ? url.toLocalFile() : url.toString());
    }
    if (goesOn) {
        mEntries.append(entry);
        if (!mLoading) {
            emit entryChanged(int(mEntries.size()) - 1);
        }
    } else if (!entry.text.isEmpty() || !entry.pictures.isEmpty() || !entry.files.isEmpty()) {
        add(entry);
    }
}

// Only what is new is in it
void AgentChat::updateStep(const QJsonObject &update)
{
    const QString id = update.value("toolCallId"_L1).toString();
    int index = int(mEntries.size()) - 1;
    while (index >= 0 && (mEntries[index].kind != Entry::Step || mEntries[index].id != id)) {
        index--;
    }
    Entry entry = index >= 0 ? mEntries[index] : Entry{Entry::Step, id};
    if (entry.status.isEmpty()) {
        entry.status = u"pending"_s;
        entry.type = u"other"_s;
    }
    const auto take = [&](QLatin1StringView name, QString &to) {
        if (update.value(name).isString()) {
            to = update.value(name).toString();
        }
    };
    take("title"_L1, entry.text);
    entry.text = visibleText(entry.text);
    take("kind"_L1, entry.type);
    take("status"_L1, entry.status);
    const QJsonObject input = update.value("rawInput"_L1).toObject();
    if (!input.isEmpty()) {
        entry.arguments = input;
        entry.command = visibleText(input.value("command"_L1).toString());
    }
    const QJsonArray places = update.value("locations"_L1).toArray();
    if (!places.isEmpty()) {
        entry.path = places[0]["path"_L1].toString();
        entry.line = places[0]["line"_L1].toInt();
    }
    if (update.value("content"_L1).isArray()) {
        entry.output.clear();
        entry.changes.clear();
        entry.pictures.clear();
        for (const QJsonValue &part : update.value("content"_L1).toArray()) {
            const QJsonObject block = part["content"_L1].toObject();
            const QString text = block.value("text"_L1).toString();
            if (part["type"_L1].toString() == "diff"_L1) {
                entry.changes.append({part["path"_L1].toString(), part["oldText"_L1].toString(), part["newText"_L1].toString()});
            } else if (block.value("type"_L1).toString() == "image"_L1) {
                entry.pictures.append(pictureIn(block));
            } else if (!text.isEmpty()) {
                entry.output += (entry.output.isEmpty() ? QString() : u"\n\n"_s) + text;
            }
        }
        entry.output = cut(entry.output, longestOutput);
    }
    mStepEnded = mStepEnded || entry.isDone();
    if (index < 0) {
        add(entry);
        return;
    }
    mEntries[index] = entry;
    if (!mLoading) {
        emit entryChanged(index);
    }
}

void AgentChat::readOptions(const QJsonObject &from)
{
    if (!from.value("configOptions"_L1).isArray()) {
        return;
    }
    const QList<Option> before = mHasModes ? mOptions : QList<Option>();
    mOptions.clear();
    for (const QJsonValue &one : from.value("configOptions"_L1).toArray()) {
        if (one["type"_L1].toString() != "select"_L1) {
            continue;
        }
        Option option{one["id"_L1].toString(), visibleText(one["name"_L1].toString()), visibleText(one["description"_L1].toString()),
                      one["category"_L1].toString(), one["currentValue"_L1].toString(), {}};
        QJsonArray values;
        for (const QJsonValue &value : one["options"_L1].toArray()) {
            if (value["options"_L1].isArray()) { // A group
                for (const QJsonValue &inside : value["options"_L1].toArray()) {
                    values.append(inside);
                }
            } else {
                values.append(value);
            }
        }
        for (const QJsonValue &value : std::as_const(values)) {
            option.choices.append({value["value"_L1].toString(), visibleText(value["name"_L1].toString()), visibleText(value["description"_L1].toString())});
        }
        mOptions.append(option);
    }
    for (const Option &option : before) {
        if (option.id == "mode"_L1) {
            mOptions.append(option);
        }
    }
}

void AgentChat::askLimits()
{
    askQuota();
    if (!mTellsLimits || mIsCounting) {
        return;
    }
    mIsCounting = true;
    QFile prices(u":/prices.txt"_s);
    const QByteArray list = prices.open(QIODevice::ReadOnly) ? prices.readAll() : QByteArray();
    QThreadPool::globalInstance()->start([guard = QPointer(this), folder = claudeFolder(), list]() {
        const TokenCost cost = readTokenCost(folder, list, QDateTime::currentDateTime());
        QMetaObject::invokeMethod(qApp, [guard, cost]() {
            if (guard) {
                guard->mIsCounting = false;
                guard->mCost = cost;
                emit guard->limitsChanged();
            }
        });
    });
}

void AgentChat::askQuota(bool isOpening)
{
    if (mTellsLimits) {
        mRpc.call(u"quota/status"_s, {}, [this, isOpening](const QJsonObject &result, const QJsonObject &error) {
            if (error.isEmpty()) {
                readLimits(result);
            }
            if (isOpening) {
                goOn();
            }
        });
    }
}

void AgentChat::readLimits(const QJsonObject &quota)
{
    QList<Limit> limits;
    Billing billing{mBilling.paidLogin};
    for (const QJsonValue &pool : quota.value("pools"_L1).toArray()) {
        if (pool["poolId"_L1].toString() == "extra_usage"_L1) {
            billing.extra = pool["state"_L1].toString() == "unavailable"_L1 ? Billing::Off : Billing::On;
        }
        for (const QJsonValue &meter : pool["meters"_L1].toArray()) {
            if (meter["usedPercent"_L1].isDouble()) {
                const QString name = (pool["poolId"_L1].toString() == "plan"_L1 ? meter : pool)["label"_L1].toString(); // The others are for one model
                static const QRegularExpression duration(u"^P(?:(\\d+)D)?(?:T(\\d+)H)?$"_s); // P7D or PT5H
                const auto window = duration.match(meter["window"_L1].toString());
                limits.append({visibleText(name), meter["usedPercent"_L1].toDouble(), QDateTime::fromString(meter["resetsAt"_L1].toString(), Qt::ISODate).toLocalTime(),
                               (window.captured(1).toInt() * 24 + window.captured(2).toInt()) * qint64(3600)});
            }
        }
    }
    if (mLimits != limits || mBilling != billing) {
        mLimits = limits;
        mBilling = billing;
        emit limitsChanged();
        checkBilling();
    }
}

// What is not known to be a plan counts as paid, as it is better to ask once too often
void AgentChat::readLogin(const QJsonObject &status)
{
    constexpr int longest = 120;
    QString paid;
    for (const QJsonValue &account : status.value("accounts"_L1).toArray()) {
        const QJsonValue more = account["_meta"_L1]["claudeCode"_L1];
        const bool isPlan = more["kind"_L1].toString() == "account"_L1 && !more["plan"_L1].toString().isEmpty();
        if (account["active"_L1].toBool() && !isPlan) {
            const QString label = account["label"_L1].toString(), about = account["description"_L1].toString();
            paid = visibleText(about.isEmpty() ? label : tr("%1 (%2)").arg(label, about)).left(longest);
            paid = paid.isEmpty() ? tr("Unknown login") : paid;
        }
    }
    if (mBilling.paidLogin != paid) {
        mBilling.paidLogin = paid;
        emit limitsChanged();
        checkBilling();
    }
}

static QSet<QString> acceptedLogins; // Those that are paid for, and an empty one for extra usage

bool AgentChat::mustAccept() const
{
    return mBilling.canCost() && !acceptedLogins.contains(mBilling.paidLogin);
}

void AgentChat::checkBilling()
{
    if (mBilling.paidLogin.isEmpty() && mBilling.extra == Billing::Off) {
        acceptedLogins.remove(QString()); // It is asked again when it is turned on again
    }
    if ((mState == Idle && mustAccept()) || (mState == CanCost && !mustAccept())) {
        goOn();
    }
}

void AgentChat::accept(const QString &paidLogin)
{
    acceptedLogins.insert(paidLogin);
    for (AgentChat *chat : QList<AgentChat *>(chats)) {
        if (!chat->isCopy()) { // Those are for the other computer to decide
            chat->checkBilling();
        }
    }
}

void AgentChat::readModes(const QJsonObject &modes)
{
    const auto isMode = [](const Option &option) { return option.category == "mode"_L1; };
    auto mode = std::find_if(mOptions.begin(), mOptions.end(), isMode);
    if (mode == mOptions.end()) {
        if (!modes.value("availableModes"_L1).isArray()) {
            return;
        }
        mHasModes = true;
        Option option{u"mode"_s, tr("Mode"), {}, u"mode"_s, {}, {}};
        for (const QJsonValue &one : modes.value("availableModes"_L1).toArray()) {
            option.choices.append({one["id"_L1].toString(), visibleText(one["name"_L1].toString()), visibleText(one["description"_L1].toString())});
        }
        mOptions.append(option);
        mode = mOptions.end() - 1;
    }
    if (modes.value("currentModeId"_L1).isString()) {
        mode->value = modes.value("currentModeId"_L1).toString();
    }
}
