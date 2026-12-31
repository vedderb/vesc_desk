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

#include "agentchat.h"
#include "agentclient.h"
#include "dialogs.h"
#include "shell.h"
#include "version.h"
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr int protocol = 1;
constexpr int notLoggedIn = -32000;
constexpr qsizetype longestOutput = 20000; // Of a step
constexpr int mostEarlier = 8;
constexpr int thumbnailSide = 480; // Twice or three times what is shown, for screens with many pixels
constexpr int widestPicture = 2000; // More is made smaller by the agents too
constexpr qsizetype largestPicture = 3 * 1024 * 1024;

struct Known {
    QString agent, name;
    QString adapter; // The program
    QString command; // The agent itself, as the user installed it
    QString variable; // Tells the adapter where that is
    QString page;
};

const QList<Known> &known()
{
    static const QList<Known> list{
        {u"claude"_s, u"Claude"_s, u"claude-agent-acp"_s, u"claude"_s, u"CLAUDE_CODE_EXECUTABLE"_s,
         u"https://github.com/agentclientprotocol/claude-agent-acp/releases"_s},
        {u"codex"_s, u"Codex"_s, u"codex-acp"_s, u"codex"_s, {}, u"https://github.com/agentclientprotocol/codex-acp/releases"_s},
    };
    return list;
}

Known find(const QString &agent)
{
    const auto one = std::find_if(known().cbegin(), known().cend(), [&](const Known &known) { return known.agent == agent; });
    return one == known().cend() ? Known() : *one;
}

// In the PATH, or in the folder for them, where the archives can be unpacked with a folder for each version
QString findAdapter(const QString &program)
{
    if (const QString path = QStandardPaths::findExecutable(program); !path.isEmpty()) {
        return path;
    }
    QStringList folders{AgentChat::adapterFolder()};
    const QFileInfoList inside = QDir(folders[0]).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QFileInfo &folder : inside) {
        folders.append(folder.filePath());
    }
    return QStandardPaths::findExecutable(program, folders);
}

// The PATH of the desktop is not always the one of the shell
QString findCommand(const QString &name)
{
    const QString path = QStandardPaths::findExecutable(name);
    return path.isEmpty() ? QStandardPaths::findExecutable(name, {QDir::homePath() + u"/.local/bin"_s}) : path;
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
    return find(agent).name;
}

QString AgentChat::pageOf(const QString &agent)
{
    return find(agent).page;
}

QString AgentChat::adapterFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/repowatch/agents"_s;
}

AgentChat::AgentChat(const QString &agent, const QString &folder, const QString &tab, QObject *parent)
    : QObject(parent), mAgent(agent), mFolder(folder), mTab(tab)
{
    connect(&mRpc, &JsonRpc::requested, this, &AgentChat::request);
    connect(&mRpc, &JsonRpc::notified, this, [this](const QString &method, const QJsonObject &params) {
        if (method == "session/update"_L1 && params.value("sessionId"_L1).toString() == mSession) {
            update(params.value("update"_L1).toObject());
        } else if (method == "$/cancel_request"_L1) { // It does not need the answer any more
            removeQuestion(params.value("requestId"_L1));
        }
    });
    connect(&mRpc, &JsonRpc::ended, this, [this](const QString &reason) {
        mStopping = false;
        mQuestions.clear();
        emit questionsChanged();
        endTurn();
        if (std::exchange(mLoading, false)) {
            emit replaced(); // What was read until then
        }
        if (std::exchange(mIsReady, false) || mState != Failed) { // Or it is known what was wrong
            setState(Failed, tr("%1 ended: %2").arg(name(), reason));
        }
    });
}

AgentChat::~AgentChat()
{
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
    const Known known = find(mAgent);
    const QString adapter = findAdapter(known.adapter);
    if (adapter.isEmpty()) {
        setState(Missing);
        return;
    }
    setState(Starting);
    QProcessEnvironment environment = shellEnvironment();
    environment.insert(u"REPOWATCH_TAB"_s, mTab); // See runAgentCommand()
    if (const QString command = findCommand(known.command); !command.isEmpty() && !known.variable.isEmpty() && !environment.contains(known.variable)) {
        environment.insert(known.variable, command); // Instead of one that comes with the adapter
    }
    mRpc.start(adapter, environment, mFolder);
    const QJsonObject capabilities{{u"elicitation"_s, QJsonObject{{u"form"_s, QJsonObject()}}}, {u"session"_s, QJsonObject{{u"notices"_s, QJsonObject()}}}};
    const QJsonObject client{{u"name"_s, QStringLiteral(APP_NAME)}, {u"title"_s, QStringLiteral(APP_NAME)}, {u"version"_s, QString::fromUtf8(buildVersion())}};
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
        mTakesGuide = sessions.value("systemPrompt"_L1).isObject();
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
    const bool wasLoading = std::exchange(mLoading, false);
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
    setState(Idle);
    if (!mWaiting.isEmpty()) {
        const ChatMessage next = mWaiting.takeFirst();
        emit waitingChanged();
        sendNow(next);
    } else if (mEntries.isEmpty()) {
        readEarlier();
    }
}

void AgentChat::readEarlier()
{
    if (!mCanList || !mCanLoad) {
        return;
    }
    mRpc.call(u"session/list"_s, {{u"cwd"_s, mFolder}}, [this](const QJsonObject &result, const QJsonObject &) {
        mEarlier.clear();
        for (const QJsonValue &one : result.value("sessions"_L1).toArray()) {
            const QString id = one["sessionId"_L1].toString();
            if (id != mSession && QDir(one["cwd"_L1].toString()) == QDir(mFolder)) {
                mEarlier.append({id, visibleText(one["title"_L1].toString()).simplified(), QDateTime::fromString(one["updatedAt"_L1].toString(), Qt::ISODate).toLocalTime()});
            }
        }
        std::stable_sort(mEarlier.begin(), mEarlier.end(), [](const Earlier &a, const Earlier &b) { return a.time > b.time; });
        mEarlier.resize(qMin(mEarlier.size(), mostEarlier));
        emit replaced();
    });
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
        emit waitingChanged();
    }
}

void AgentChat::sendNow(const ChatMessage &message)
{
    Entry entry{Entry::User};
    entry.text = message.text.trimmed();
    entry.files = message.files;
    QJsonArray prompt;
    if (!entry.text.isEmpty()) {
        prompt.append(QJsonObject{{u"type"_s, u"text"_s}, {u"text"_s, entry.text}});
    }
    for (const ChatMessage::Picture &picture : message.pictures) {
        entry.pictures.append(thumbnail(picture.image));
        prompt.append(blockOf(picture));
    }
    for (const QString &file : message.files) {
        prompt.append(blockOf(file));
    }
    const qsizetype before = mEntries.size();
    add(entry);
    mStopping = false;
    mWorked.start(); // Also when it was working on the one before
    setState(Working);
    mRpc.call(u"session/prompt"_s, {{u"sessionId"_s, mSession}, {u"prompt"_s, prompt}}, [this, message, before](const QJsonObject &result, const QJsonObject &error) {
        const QString reason = result.value("stopReason"_L1).toString();
        const bool isStopped = std::exchange(mStopping, false);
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
        if (!mWaiting.isEmpty()) {
            const ChatMessage next = mWaiting.takeFirst();
            emit waitingChanged();
            sendNow(next);
        } else {
            setState(Idle);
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
    const QList<Question> open = std::exchange(mQuestions, {});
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
    if (const auto match = attached.match(text); kind == Entry::User && match.hasMatch()) {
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
    if (const QJsonObject input = update.value("rawInput"_L1).toObject(); !input.isEmpty()) {
        entry.arguments = input;
        entry.command = visibleText(input.value("command"_L1).toString());
    }
    if (const QJsonArray places = update.value("locations"_L1).toArray(); !places.isEmpty()) {
        entry.path = places[0]["path"_L1].toString();
        entry.line = places[0]["line"_L1].toInt();
    }
    if (update.value("content"_L1).isArray()) {
        entry.output.clear();
        entry.changes.clear();
        entry.pictures.clear();
        for (const QJsonValue &part : update.value("content"_L1).toArray()) {
            const QJsonObject block = part["content"_L1].toObject();
            if (part["type"_L1].toString() == "diff"_L1) {
                entry.changes.append({part["path"_L1].toString(), part["oldText"_L1].toString(), part["newText"_L1].toString()});
            } else if (block.value("type"_L1).toString() == "image"_L1) {
                entry.pictures.append(pictureIn(block));
            } else if (const QString text = block.value("text"_L1).toString(); !text.isEmpty()) {
                entry.output += (entry.output.isEmpty() ? QString() : u"\n\n"_s) + text;
            }
        }
        entry.output = cut(entry.output, longestOutput);
    }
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
