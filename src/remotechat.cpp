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

#include "remotechat.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QTemporaryDir>

using namespace Qt::StringLiterals;

constexpr int tellMs = 50; // Text comes in very small parts

// ---- What is sent ----

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Choice &choice)
{
    return stream << choice.value << choice.name << choice.about;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Choice &choice)
{
    return stream >> choice.value >> choice.name >> choice.about;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Option &option)
{
    return stream << option.id << option.name << option.about << option.category << option.value << option.choices;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Option &option)
{
    return stream >> option.id >> option.name >> option.about >> option.category >> option.value >> option.choices;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Task &task)
{
    return stream << task.text << task.status;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Task &task)
{
    return stream >> task.text >> task.status;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Limit &limit)
{
    return stream << limit.name << limit.percent << limit.resets << limit.seconds;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Limit &limit)
{
    return stream >> limit.name >> limit.percent >> limit.resets >> limit.seconds;
}

static QDataStream &operator<<(QDataStream &stream, const TokenCost &cost)
{
    return stream << cost.isRead << cost.day << cost.month << cost.since << cost.withoutPrice << cost.checked;
}

static QDataStream &operator>>(QDataStream &stream, TokenCost &cost)
{
    return stream >> cost.isRead >> cost.day >> cost.month >> cost.since >> cost.withoutPrice >> cost.checked;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Earlier &earlier)
{
    return stream << earlier.id << earlier.title << earlier.time;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Earlier &earlier)
{
    return stream >> earlier.id >> earlier.title >> earlier.time;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Change &change)
{
    return stream << change.path << change.before << change.now;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Change &change)
{
    return stream >> change.path >> change.before >> change.now;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Thumbnail &picture)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (picture.image.hasAlphaChannel()) {
        picture.image.save(&buffer, "PNG");
    } else {
        picture.image.save(&buffer, "JPG", 85);
    }
    return stream << bytes << picture.size;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Thumbnail &picture)
{
    QByteArray bytes;
    stream >> bytes >> picture.size;
    picture.image = QImage::fromData(bytes);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Entry &entry)
{
    const bool isThere = !entry.path.isEmpty() && QFileInfo(entry.path).isFile();
    return stream << quint8(entry.kind) << entry.id << entry.text << entry.pictures << entry.files << entry.type << entry.status << entry.path
                  << qint32(entry.line) << isThere << entry.command << entry.arguments << entry.output << entry.changes;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Entry &entry)
{
    quint8 kind = 0;
    qint32 line = 0;
    stream >> kind >> entry.id >> entry.text >> entry.pictures >> entry.files >> entry.type >> entry.status >> entry.path
           >> line >> entry.isThere >> entry.command >> entry.arguments >> entry.output >> entry.changes;
    entry.kind = AgentChat::Entry::Kind(kind);
    entry.line = line;
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const AgentChat::Question::Field &field)
{
    return stream << field.name << field.title << field.about << quint8(field.type) << field.choices;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Question::Field &field)
{
    quint8 type = 0;
    stream >> field.name >> field.title >> field.about >> type >> field.choices;
    field.type = AgentChat::Question::Field::Type(type);
    return stream;
}

// There its ID is the key, so that an answer is never for another question
static QDataStream &operator<<(QDataStream &stream, const AgentChat::Question &question)
{
    return stream << QJsonValue(question.key) << question.isPermission << question.step << question.text << question.choices << question.fields;
}

static QDataStream &operator>>(QDataStream &stream, AgentChat::Question &question)
{
    return stream >> question.id >> question.isPermission >> question.step >> question.text >> question.choices >> question.fields;
}

// ---- In the window on another computer ----

RemoteChat::RemoteChat(const QString &agent, const QString &folder, QObject *parent) : AgentChat(agent, folder, QString(), parent)
{
}

void RemoteChat::connected()
{
    mAnswered.clear();
    if (mIsWatched) {
        emit wanted(MessageLink::WatchChat, QByteArray());
    }
    for (const Sent &sent : std::as_const(mSent)) {
        emit wanted(MessageLink::ChatAction, sent.bytes);
    }
}

void RemoteChat::watch()
{
    if (!mIsWatched) {
        mIsWatched = true;
        emit wanted(MessageLink::WatchChat, QByteArray());
    }
}

void RemoteChat::send(const ChatMessage &message)
{
    if (message.isEmpty() || (state() != Idle && state() != Working)) {
        return;
    }
    QList<QByteArray> pictures;
    for (const ChatMessage::Picture &picture : message.pictures) {
        bool isPhoto = false;
        pictures.append(packedPicture(picture.image, isPhoto));
    }
    QList<std::pair<QString, QByteArray>> files; // The agent can not read them here
    for (const QString &path : message.files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            emit refused(message, tr("%1 can not be read. Remove it from the message, or add it again.").arg(QDir::toNativeSeparators(path)));
            return;
        }
        files.append({QFileInfo(path).fileName(), file.readAll()});
    }
    const QUuid id = QUuid::createUuid();
    const QByteArray bytes = packMessage(quint8(Send), packMessage(id, message.text, pictures, files));
    if (bytes.size() > mostInMessage) {
        emit refused(message, tr("The pictures and files are too large for one message. Remove some of them."));
        return;
    }
    mSent.append({id, message, bytes});
    emit wanted(MessageLink::ChatAction, mSent.last().bytes);
}

void RemoteChat::answered(const QJsonValue &question)
{
    mAnswered.append(question);
    mQuestions.removeIf([&](const Question &one) { return one.id == question; });
    emit questionsChanged();
}

void RemoteChat::answer(const QJsonValue &question, const QString &choice)
{
    act(AnswerChoice, question, choice);
    answered(question);
}

void RemoteChat::answer(const QJsonValue &question, const QJsonObject &fields)
{
    act(AnswerForm, question, fields);
    answered(question);
}

void RemoteChat::skip(const QJsonValue &question)
{
    act(Skip, question);
    answered(question);
}

void RemoteChat::take(MessageLink::Type type, const QByteArray &bytes)
{
    if (type == MessageLink::ChatHead) {
        takeHead(bytes);
    } else if (type == MessageLink::ChatEntries) {
        takeEntries(bytes);
    } else if (type == MessageLink::ChatQuestions) {
        takeQuestions(bytes);
    } else if (type == MessageLink::ChatTaken) {
        QUuid id;
        bool isGood = false;
        const auto sent = readMessage(bytes, id, isGood) ? std::find_if(mSent.begin(), mSent.end(), [&](const Sent &one) { return one.id == id; }) : mSent.end();
        if (sent != mSent.end()) {
            const ChatMessage message = mSent.takeAt(sent - mSent.begin()).message;
            if (!isGood) {
                emit refused(message, QString()); // It ended meanwhile, which the user sees
            }
        }
    }
}

void RemoteChat::takeHead(const QByteArray &bytes)
{
    qint64 worked = 0;
    QByteArray packed;
    quint8 state = 0;
    QString problem, title;
    QList<Earlier> earlier;
    QList<Option> options;
    QList<Task> plan;
    QList<Choice> commands;
    QStringList waiting, deletable;
    QList<Limit> limits;
    TokenCost cost;
    Billing billing;
    quint8 extra = 0;
    double contextUsed = 0;
    bool takesPictures = false, asks = false;
    quint32 attentions = 0;
    if (!readMessage(bytes, worked, packed)) {
        return;
    }
    packed = qUncompress(packed);
    if (!readMessage(packed, state, problem, title, earlier, options, plan, commands, waiting, contextUsed, takesPictures, asks, attentions)) {
        return;
    }
    if (!readMessage(packed, state, problem, title, earlier, options, plan, commands, waiting, contextUsed, takesPictures, asks, attentions, deletable)) {
        deletable.clear(); // An older one does not tell them
    }
    if (!readMessage(packed, state, problem, title, earlier, options, plan, commands, waiting, contextUsed, takesPictures, asks, attentions, deletable, limits)) {
        limits.clear(); // The same
    }
    if (!readMessage(packed, state, problem, title, earlier, options, plan, commands, waiting, contextUsed, takesPictures, asks, attentions, deletable, limits, cost)) {
        cost = {};
    }
    if (readMessage(packed, state, problem, title, earlier, options, plan, commands, waiting, contextUsed, takesPictures, asks, attentions, deletable, limits, cost,
                    billing.paidLogin, extra)) {
        billing.extra = Billing::Extra(extra);
    } else {
        billing = {};
    }
    if (state != Working) {
        mWorked.invalidate();
    } else {
        mWorkedBefore = worked;
        mWorked.start();
    }
    mState = State(state);
    mProblem = problem;
    mTitle = title;
    mEarlier = earlier;
    mDeletable = deletable;
    mContextUsed = contextUsed;
    mTakesPictures = takesPictures;
    mAsks = asks;
    const bool isOtherBilling = mBilling != billing;
    mBilling = billing; // The state can be about it
    emit stateChanged();
    if (mOptions != options) {
        mOptions = options;
        emit optionsChanged();
    }
    if (mLimits != limits || mCost != cost || isOtherBilling) {
        mLimits = limits;
        mCost = cost;
        emit limitsChanged();
    }
    if (mPlan != plan) {
        mPlan = plan;
        emit planChanged();
    }
    if (mCommands != commands) {
        mCommands = commands;
        emit commandsChanged();
    }
    QStringList before;
    for (const ChatMessage &message : std::as_const(mWaiting)) {
        before.append(message.text);
    }
    if (before != waiting) {
        mWaiting.clear();
        for (const QString &text : std::as_const(waiting)) {
            mWaiting.append({text});
        }
        emit waitingChanged();
    }
    const bool isNewAttention = mIsKnown && mAttentions != attentions;
    mAttentions = attentions;
    mIsKnown = true;
    if (isNewAttention) {
        emit attention();
    }
}

void RemoteChat::takeEntries(const QByteArray &bytes)
{
    quint32 conversation = 0;
    bool isAll = false;
    qint32 first = 0;
    QByteArray packed;
    QList<Entry> entries;
    if (!readMessage(bytes, conversation, isAll, first, packed) || !readMessage(qUncompress(packed), entries)
        || first < 0 || first > mEntries.size() || (!isAll && conversation != mConversation)) {
        return;
    }
    // After the connection was lost it is mostly the same, and the user stays where they were
    const bool isSame = mIsLoaded && conversation == mConversation && entries.size() + first >= mEntries.size();
    mConversation = conversation;
    mIsLoaded = true;
    if (isAll && !isSame) {
        mEntries = entries;
        emit replaced();
        return;
    }
    for (qsizetype i = 0; i < entries.size(); i++) {
        const qsizetype index = first + i;
        if (index >= mEntries.size()) {
            mEntries.append(entries[i]);
            emit entryAdded();
        } else if (mEntries[index] != entries[i]) {
            mEntries[index] = entries[i];
            emit entryChanged(int(index));
        }
    }
}

void RemoteChat::takeQuestions(const QByteArray &bytes)
{
    QList<Question> questions;
    if (!readMessage(bytes, questions)) {
        return;
    }
    const auto isIn = [&](const QJsonValue &id) {
        return std::any_of(questions.cbegin(), questions.cend(), [&](const Question &question) { return question.id == id; });
    };
    mAnswered.removeIf([&](const QJsonValue &id) { return !isIn(id); });
    questions.removeIf([this](const Question &question) { return mAnswered.contains(question.id); });
    mQuestions = questions;
    emit questionsChanged();
}

// ---- Where the agent runs ----

SharedChat *SharedChat::of(AgentChat *chat)
{
    auto *shared = chat->findChild<SharedChat *>(Qt::FindDirectChildrenOnly);
    return shared ? shared : new SharedChat(chat);
}

SharedChat::SharedChat(AgentChat *chat) : QObject(chat), mChat(chat), mConversation(QRandomGenerator::global()->generate())
{
    mTimer.setSingleShot(true);
    mTimer.setInterval(tellMs);
    connect(&mTimer, &QTimer::timeout, this, &SharedChat::tell);
    const auto soon = [this]() {
        if (!mTimer.isActive()) {
            mTimer.start();
        }
    };
    for (const auto signal : {&AgentChat::stateChanged, &AgentChat::optionsChanged, &AgentChat::planChanged, &AgentChat::commandsChanged,
                              &AgentChat::waitingChanged, &AgentChat::limitsChanged}) {
        connect(chat, signal, this, soon);
    }
    connect(chat, &AgentChat::attention, this, [this, soon]() {
        mAttentions++;
        soon();
    });
    connect(chat, &AgentChat::questionsChanged, this, [this, soon]() {
        mHasQuestions = true;
        soon();
    });
    connect(chat, &AgentChat::replaced, this, [this, soon]() {
        mConversation++;
        mIsReplaced = true;
        soon();
    });
    connect(chat, &AgentChat::entryAdded, this, [this, soon]() {
        mChanged.insert(int(mChat->entries().size()) - 1);
        soon();
    });
    connect(chat, &AgentChat::entryChanged, this, [this, soon](int index) {
        mChanged.insert(index);
        soon();
    });
}

void SharedChat::Window::send(MessageLink::Type type, const QByteArray &bytes, const QString &name) const
{
    link->sendLarge(type, packMessage(tab, id, bytes), name.isEmpty() ? QString() : tab + u' ' + id + u' ' + name);
}

void SharedChat::add(MessageLink *link, const QString &tab, const QString &id)
{
    if (std::none_of(mWindows.cbegin(), mWindows.cend(), [&](const Window &window) { return window.link == link; })) {
        tell();
        mWindows.append({link, tab, id});
        mWindows.last().send(MessageLink::ChatHead, packMessage(mChat->workedMs(), head()));
    }
}

void SharedChat::forget(MessageLink *link)
{
    mWindows.removeIf([&](const Window &window) { return window.link == link; });
}

void SharedChat::watch(MessageLink *link)
{
    tell(); // The others would not get it any more
    for (Window &window : mWindows) {
        if (window.link == link && !window.sees) {
            window.sees = true;
            sendAll(window);
        }
    }
}

void SharedChat::sendAll(const Window &window) const
{
    window.send(MessageLink::ChatEntries, entries(0, int(mChat->entries().size()), true));
    window.send(MessageLink::ChatQuestions, questions());
}

void SharedChat::tell()
{
    mTimer.stop();
    mWindows.removeIf([](const Window &window) { return !window.link; });
    QList<int> changed(mChanged.cbegin(), mChanged.cend());
    mChanged.clear();
    std::sort(changed.begin(), changed.end());
    const bool isReplaced = mIsReplaced, hasQuestions = mHasQuestions;
    mIsReplaced = mHasQuestions = false;
    const auto last = std::find_if(mWindows.cbegin(), mWindows.cend(), [](const Window &window) { return window.sees; });
    for (qsizetype i = 0; i < changed.size() && !isReplaced && last != mWindows.cend(); i++) {
        const QByteArray bytes = entries(changed[i], 1, false);
        for (const Window &window : std::as_const(mWindows)) {
            if (window.sees) { // A slow connection gets the newest one, and not each one between
                window.send(MessageLink::ChatEntries, bytes, u"%1 %2"_s.arg(mConversation).arg(changed[i]));
            }
        }
    }
    for (const Window &window : std::as_const(mWindows)) {
        if (window.sees && isReplaced) {
            sendAll(window);
        } else if (window.sees && hasQuestions) { // After the steps that they are about, as the user has to see those
            window.send(MessageLink::ChatQuestions, questions());
        }
    }
    const QByteArray now = head();
    if (mHead != now) {
        mHead = now;
        for (const Window &window : std::as_const(mWindows)) {
            window.send(MessageLink::ChatHead, packMessage(mChat->workedMs(), now), u"head"_s);
        }
    }
}

QByteArray SharedChat::head() const
{
    QStringList waiting;
    for (const ChatMessage &message : mChat->waiting()) {
        waiting.append(message.text);
    }
    return qCompress(packMessage(quint8(mChat->state()), mChat->problem(), mChat->title(), mChat->earlier(), mChat->options(), mChat->plan(), mChat->commands(),
                                 waiting, mChat->contextUsed(), mChat->takesPictures(), mChat->isAsking(), mAttentions, mChat->deletable(), mChat->limits(), mChat->cost(),
                                 mChat->billing().paidLogin, quint8(mChat->billing().extra)), 1);
}

QByteArray SharedChat::entries(int first, int count, bool isAll) const
{
    return packMessage(mConversation, isAll, qint32(first), qCompress(packMessage(mChat->entries().mid(first, count)), 1));
}

QByteArray SharedChat::questions() const
{
    return packMessage(mChat->questions());
}

QString SharedChat::act(MessageLink *link, const QByteArray &bytes)
{
    quint8 action = 0;
    QByteArray values;
    QString text, value;
    QJsonValue question, key;
    QJsonObject fields;
    QStringList sessions;
    QUuid id;
    if (!readMessage(bytes, action, values)) {
        return {};
    }
    const bool isAnswer = action == RemoteChat::AnswerChoice || action == RemoteChat::AnswerForm || action == RemoteChat::Skip;
    if (isAnswer) {
        const QList<AgentChat::Question> &questions = mChat->questions();
        const auto found = readMessage(values, question)
                               ? std::find_if(questions.cbegin(), questions.cend(), [&](const AgentChat::Question &one) { return one.key == question.toString(); })
                               : questions.cend();
        if (found == questions.cend()) {
            return {}; // It was answered here meanwhile
        }
        question = found->id;
    }
    if (action == RemoteChat::Start) {
        mChat->start();
    } else if (action == RemoteChat::Open && readMessage(values, text)) {
        mChat->open(text);
    } else if (action == RemoteChat::Delete && readMessage(values, sessions)) {
        mChat->deleteEarlier(sessions);
    } else if (action == RemoteChat::AnswerChoice && readMessage(values, key, text)) {
        mChat->answer(question, text);
    } else if (action == RemoteChat::AnswerForm && readMessage(values, key, fields)) {
        mChat->answer(question, fields);
    } else if (action == RemoteChat::Skip) {
        mChat->skip(question);
    } else if (action == RemoteChat::SetOption && readMessage(values, text, value)) {
        mChat->setOption(text, value);
    } else if (action == RemoteChat::Stop) {
        mChat->stop();
    } else if (action == RemoteChat::AskLimits) {
        mChat->askLimits();
    } else if (action == RemoteChat::Accept && readMessage(values, text)) {
        mChat->accept(text);
    } else if (action == RemoteChat::OpenLink && readMessage(values, text)) {
        return text;
    } else if (action == RemoteChat::Send) {
        const bool isGood = take(values, id);
        for (const Window &window : std::as_const(mWindows)) {
            if (window.link == link) {
                window.send(MessageLink::ChatTaken, packMessage(id, isGood));
            }
        }
    }
    return {};
}

// The agent can read them as long as this program runs. It is a pointer because a restart replaces the program without
// removing static objects, so the folder would stay.
static QTemporaryDir *receivedFiles = nullptr;

static void removeReceivedFiles()
{
    delete receivedFiles;
    receivedFiles = nullptr;
}

bool SharedChat::take(const QByteArray &bytes, QUuid &id)
{
    ChatMessage message;
    QList<QByteArray> pictures;
    QList<std::pair<QString, QByteArray>> files;
    if (!readMessage(bytes, id, message.text, pictures, files)) {
        return false;
    } else if (mTaken.contains(id)) {
        return true;
    } else if (mChat->state() != AgentChat::Idle && mChat->state() != AgentChat::Working) {
        return false;
    }
    for (const QByteArray &picture : std::as_const(pictures)) {
        message.pictures.append({QImage::fromData(picture)});
    }
    if (!receivedFiles && !files.isEmpty()) {
        receivedFiles = new QTemporaryDir;
        connect(qApp, &QCoreApplication::aboutToQuit, removeReceivedFiles);
    }
    static int number = 0;
    for (const auto &[name, content] : std::as_const(files)) {
        const QString own = receivedFiles->filePath(QString::number(++number));
        const QString last = QFileInfo(name).fileName();
        QFile file(own + u'/' + (last.isEmpty() || last == ".."_L1 ? u"file"_s : last));
        if (!QDir().mkpath(own) || !file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
            return false;
        }
        message.files.append(file.fileName());
    }
    mTaken.insert(id);
    mChat->send(message);
    return true;
}
