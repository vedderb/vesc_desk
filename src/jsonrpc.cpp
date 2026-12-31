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

#include "jsonrpc.h"
#include <QJsonDocument>
#include <QPointer>

using namespace Qt::StringLiterals;

namespace {

constexpr int endMs = 1500;
constexpr qsizetype mostErrors = 4000;
constexpr qsizetype longestLine = 256 * 1024 * 1024; // With pictures and whole files in it. More is something else than messages.

} // namespace

JsonRpc::JsonRpc(QObject *parent) : QObject(parent)
{
    connect(&mProcess, &QProcess::readyReadStandardOutput, this, &JsonRpc::read);
    connect(&mProcess, &QProcess::readyReadStandardError, this, [this]() {
        mErrors = (mErrors + mProcess.readAllStandardError()).right(mostErrors);
    });
    connect(&mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit ended(mProcess.errorString());
        }
    });
    connect(&mProcess, &QProcess::finished, this, [this]() {
        read();
        mCalls.clear();
        const QString errors = QString::fromUtf8(mErrors).trimmed();
        emit ended(errors.isEmpty() ? mProcess.errorString() : errors.section(u'\n', -3));
    });
}

JsonRpc::~JsonRpc()
{
    mProcess.disconnect(this);
    stop();
}

void JsonRpc::stop()
{
    const QSignalBlocker blocker(this); // Nobody is told that it ended
    close();
    if (isRunning() && !mProcess.waitForFinished(endMs)) {
        mProcess.terminate();
        if (!mProcess.waitForFinished(endMs)) {
            mProcess.kill();
            mProcess.waitForFinished(endMs);
        }
    }
    mCalls.clear();
}

void JsonRpc::close()
{
    if (isRunning()) {
        mProcess.waitForBytesWritten(endMs);
        mProcess.closeWriteChannel();
    }
}

void JsonRpc::start(const QString &program, const QProcessEnvironment &environment, const QString &folder)
{
    mBuffer.clear();
    mErrors.clear();
    mProcess.setProcessEnvironment(environment);
    mProcess.setWorkingDirectory(folder);
    mProcess.start(program, QStringList());
}

void JsonRpc::send(QJsonObject message)
{
    if (isRunning()) {
        message.insert("jsonrpc"_L1, u"2.0"_s);
        mProcess.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    }
}

void JsonRpc::call(const QString &method, const QJsonObject &params, const Answer &answer)
{
    mCalls.insert(++mLastCall, answer);
    send({{u"id"_s, mLastCall}, {u"method"_s, method}, {u"params"_s, params}});
}

void JsonRpc::notify(const QString &method, const QJsonObject &params)
{
    send({{u"method"_s, method}, {u"params"_s, params}});
}

void JsonRpc::reply(const QJsonValue &id, const QJsonObject &result)
{
    send({{u"id"_s, id}, {u"result"_s, result}});
}

void JsonRpc::refuse(const QJsonValue &id, const QString &reason)
{
    constexpr int unknownMethod = -32601;
    send({{u"id"_s, id}, {u"error"_s, QJsonObject{{u"code"_s, unknownMethod}, {u"message"_s, reason}}}});
}

void JsonRpc::read()
{
    const qsizetype searched = mBuffer.size();
    mBuffer += mProcess.readAllStandardOutput();
    qsizetype start = 0;
    const QPointer<JsonRpc> self(this); // What is done with a message can delete this
    for (qsizetype end = mBuffer.indexOf('\n', searched); end >= 0; end = mBuffer.indexOf('\n', start)) {
        const QJsonDocument line = QJsonDocument::fromJson(mBuffer.sliced(start, end - start));
        start = end + 1;
        if (line.isObject()) { // Programs can also write other things there by mistake
            take(line.object());
            if (!self) {
                return;
            }
        }
    }
    mBuffer.remove(0, start);
    if (mBuffer.size() > longestLine) {
        mBuffer.clear();
        mProcess.kill();
    }
}

void JsonRpc::take(const QJsonObject &message)
{
    const QJsonValue id = message.value("id"_L1);
    const QString method = message.value("method"_L1).toString();
    const QJsonObject params = message.value("params"_L1).toObject();
    if (method.isEmpty()) {
        if (const Answer answer = mCalls.take(id.toInt(-1))) {
            answer(message.value("result"_L1).toObject(), message.value("error"_L1).toObject());
        }
    } else if (id.isUndefined()) {
        emit notified(method, params);
    } else {
        emit requested(id, method, params);
    }
}
