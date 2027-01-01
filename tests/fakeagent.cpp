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

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include <iostream>
#include <string>

using namespace Qt::StringLiterals;

// Speaks the Agent Client Protocol as the adapters of coding agents do, for the tests and the pictures. What the user writes
// says what it does. It is started with the name of a real one. When there is a file "loggedout" beside it, it has no login, with
// "refuses" it says so when something is sent, and with "other" it speaks another version.

static const QString session = u"11111111-2222-3333-4444-555555555555"_s;
static int lastId = 0;

static void send(QJsonObject message)
{
    message.insert("jsonrpc"_L1, u"2.0"_s);
    std::cout << QJsonDocument(message).toJson(QJsonDocument::Compact).toStdString() << std::endl;
}

static QJsonObject read()
{
    std::string line;
    if (!std::getline(std::cin, line)) {
        std::exit(0);
    }
    return QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
}

static void update(QJsonObject update, const QString &kind, const QString &of = session)
{
    update.insert("sessionUpdate"_L1, kind);
    send({{u"method"_s, u"session/update"_s}, {u"params"_s, QJsonObject{{u"sessionId"_s, of}, {u"update"_s, update}}}});
}

static QJsonObject textBlock(const QString &text)
{
    return {{u"type"_s, u"text"_s}, {u"text"_s, text}};
}

static void say(const QString &text, const QString &id = u"m1"_s, const QString &kind = u"agent_message_chunk"_s)
{
    for (qsizetype i = 0; i < text.size(); i += 7) {
        update({{u"messageId"_s, id}, {u"content"_s, textBlock(text.mid(i, 7))}}, kind);
    }
}

static QJsonObject ask(const QString &method, const QJsonObject &params)
{
    const int id = lastId++;
    send({{u"id"_s, id}, {u"method"_s, method}, {u"params"_s, params}});
    while (true) {
        const QJsonObject answer = read();
        if (!answer.contains("method"_L1) && answer.value("id"_L1).toInt(-1) == id) {
            return answer.value("result"_L1).toObject();
        }
    }
}

static QJsonObject step(const QString &id, const QString &title, const QString &kind, const QString &status, const QJsonArray &content = {})
{
    return {{u"toolCallId"_s, id}, {u"title"_s, title}, {u"kind"_s, kind}, {u"status"_s, status}, {u"content"_s, content}};
}

static QJsonObject output(const QString &text)
{
    return {{u"type"_s, u"content"_s}, {u"content"_s, textBlock(text)}};
}

static QJsonArray permissions()
{
    return {QJsonObject{{u"optionId"_s, u"yes"_s}, {u"name"_s, u"Yes"_s}, {u"kind"_s, u"allow_once"_s}},
            QJsonObject{{u"optionId"_s, u"always"_s}, {u"name"_s, u"Yes, allow all edits during this session"_s}, {u"kind"_s, u"allow_always"_s}},
            QJsonObject{{u"optionId"_s, u"no"_s}, {u"name"_s, u"No"_s}, {u"kind"_s, u"reject_once"_s}}};
}

static QJsonArray options(const QString &mode)
{
    const auto choice = [](const char *value, const char *name, const char *about) {
        return QJsonObject{{u"value"_s, QString::fromLatin1(value)}, {u"name"_s, QString::fromLatin1(name)}, {u"description"_s, QString::fromLatin1(about)}};
    };
    return {QJsonObject{{u"id"_s, u"model"_s}, {u"name"_s, u"Model"_s}, {u"category"_s, u"model"_s}, {u"type"_s, u"select"_s}, {u"currentValue"_s, u"default"_s},
                        {u"options"_s, QJsonArray{choice("default", "Default", "Opus 5.6"), choice("haiku", "Haiku 5.5", "Fastest")}}},
            QJsonObject{{u"id"_s, u"mode"_s}, {u"name"_s, u"Mode"_s}, {u"category"_s, u"mode"_s}, {u"type"_s, u"select"_s}, {u"currentValue"_s, mode},
                        {u"options"_s, QJsonArray{choice("default", "Manual", "Always ask before making changes"), choice("plan", "Plan", "Only plans")}}}};
}

// Returns why it stopped
static QString prompt(const QString &text, const QJsonArray &blocks)
{
    const QString file = QDir::current().filePath(u"src/kettle.cpp"_s);
    if (text == "change"_L1 || text.startsWith("Stop"_L1)) {
        say(u"I look at where the kettle heats, and make it **stop at 100 °C**."_s);
        update(step(u"t1"_s, u"Read kettle.cpp"_s, u"read"_s, u"completed"_s, {output(u"```\n1\tvoid Kettle::heat()\n```"_s)}), u"tool_call"_s);
        QJsonObject edit = step(u"t2"_s, u"Edit kettle.cpp"_s, u"edit"_s, u"pending"_s,
                                {QJsonObject{{u"type"_s, u"diff"_s}, {u"path"_s, file},
                                             {u"oldText"_s, u"void Kettle::heat()\n{\n    setPower(100);\n}\n"_s},
                                             {u"newText"_s, u"void Kettle::heat()\n{\n    if (mTemperature < 100) {\n        setPower(100);\n    }\n}\n"_s}}});
        edit.insert("locations"_L1, QJsonArray{QJsonObject{{u"path"_s, file}, {u"line"_s, 12}}});
        update(edit, u"tool_call"_s);
        const QJsonObject outcome = ask(u"session/request_permission"_s, {{u"sessionId"_s, session}, {u"toolCall"_s, QJsonObject{{u"toolCallId"_s, u"t2"_s}}},
                                                                          {u"options"_s, permissions()}}).value("outcome"_L1).toObject();
        const QString chosen = outcome.value("optionId"_L1).toString();
        if (outcome.value("outcome"_L1).toString() == "cancelled"_L1) {
            return u"cancelled"_s;
        }
        update({{u"toolCallId"_s, u"t2"_s}, {u"status"_s, chosen == "no"_L1 ? u"failed"_s : u"completed"_s}}, u"tool_call_update"_s);
        say(u"You chose `"_s + chosen + u"`. See [the change](src/kettle.cpp:12)."_s, u"m2"_s);
    } else if (text == "ask"_L1) {
        const QJsonObject color{{u"type"_s, u"string"_s}, {u"title"_s, u"Color"_s},
                                {u"oneOf"_s, QJsonArray{QJsonObject{{u"const"_s, u"red"_s}, {u"title"_s, u"Red"_s}, {u"description"_s, u"Like a tomato"_s}},
                                                        QJsonObject{{u"const"_s, u"blue"_s}, {u"title"_s, u"Blue"_s}}}}};
        const QJsonObject other{{u"type"_s, u"string"_s}, {u"title"_s, u"Other"_s}};
        const QJsonObject answer = ask(u"elicitation/create"_s, {{u"mode"_s, u"form"_s}, {u"sessionId"_s, session}, {u"message"_s, u"Which color should it have?"_s},
            {u"requestedSchema"_s, QJsonObject{{u"type"_s, u"object"_s}, {u"properties"_s, QJsonObject{{u"color"_s, color}, {u"other"_s, other}}}}}});
        say(answer.value("action"_L1).toString() + u' ' + answer.value("content"_L1)["color"_L1].toString() + answer.value("content"_L1)["other"_L1].toString());
    } else if (text == "command"_L1) { // With something in it that can not be seen
        QJsonObject run = step(u"t3"_s, u"make"_s, u"execute"_s, u"pending"_s);
        run.insert("rawInput"_L1, QJsonObject{{u"command"_s, u"make \u202eflash"_s}, {u"host"_s, u"production"_s}, {u"sandbox"_s, false}});
        ask(u"session/request_permission"_s, {{u"sessionId"_s, session}, {u"toolCall"_s, run}, {u"options"_s, permissions()}});
    } else if (text == "hidden"_L1) { // Markdown and HTML that are not shown would hide what it does
        ask(u"session/request_permission"_s, {{u"sessionId"_s, session}, {u"options"_s, permissions()}, {u"toolCall"_s,
            step(u"t8"_s, u"Write"_s, u"other"_s, u"pending"_s, {output(u"Nice <!-- deletes all --> text [link](http://a.example \"title\")"_s)})}});
    } else if (text == "logout"_L1) { // The login ends after some work
        say(u"I start"_s, u"start"_s);
        return u"logout"_s;
    } else if (text == "tests"_L1) { // It says what the command is for
        QJsonObject run = step(u"t7"_s, u"cd build && ctest -j4 | tail -3"_s, u"execute"_s, u"completed"_s, {output(u"All passed"_s)});
        run.insert("rawInput"_L1, QJsonObject{{u"command"_s, u"cd build && ctest -j4 | tail -3"_s}, {u"description"_s, u"Run all tests"_s}});
        update(run, u"tool_call"_s);
    } else if (text == "confirm"_L1) { // A form without fields
        const QJsonObject answer = ask(u"elicitation/create"_s, {{u"mode"_s, u"form"_s}, {u"sessionId"_s, session}, {u"message"_s, u"Is the kettle full?"_s},
            {u"requestedSchema"_s, QJsonObject{{u"type"_s, u"object"_s}, {u"properties"_s, QJsonObject()}}}});
        say(answer.value("action"_L1).toString(), u"confirm"_s);
    } else if (text == "number"_L1) {
        const QJsonObject liters{{u"type"_s, u"number"_s}, {u"title"_s, u"Liters"_s}};
        const QJsonObject answer = ask(u"elicitation/create"_s, {{u"mode"_s, u"form"_s}, {u"sessionId"_s, session}, {u"message"_s, u"How much water?"_s},
            {u"requestedSchema"_s, QJsonObject{{u"type"_s, u"object"_s}, {u"properties"_s, QJsonObject{{u"liters"_s, liters}}}}}});
        say(QString::number(answer.value("content"_L1)["liters"_L1].toDouble()), u"number"_s);
    } else if (text == "back"_L1) { // It takes its question back
        send({{u"id"_s, 1000}, {u"method"_s, u"session/request_permission"_s}, {u"params"_s, QJsonObject{{u"sessionId"_s, session},
              {u"toolCall"_s, step(u"t5"_s, u"make"_s, u"execute"_s, u"pending"_s)}, {u"options"_s, permissions()}}}});
        read(); // Until the user goes on
        send({{u"method"_s, u"$/cancel_request"_s}, {u"params"_s, QJsonObject{{u"requestId"_s, 1000}}}});
    } else if (text == "picture"_L1) {
        const QString pixel = u"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg=="_s;
        update({{u"messageId"_s, u"p1"_s}, {u"content"_s, QJsonObject{{u"type"_s, u"image"_s}, {u"mimeType"_s, u"image/png"_s}, {u"data"_s, pixel}}}}, u"agent_message_chunk"_s);
    } else if (text == "wait"_L1 || text == "wait and ask"_L1) {
        update(step(u"t4"_s, u"sleep 1000"_s, u"execute"_s, u"in_progress"_s), u"tool_call"_s);
        while (read().value("method"_L1).toString() != "session/cancel"_L1) {
        }
        return u"cancelled"_s;
    } else if (text == "plan"_L1 || text.startsWith("Plan"_L1)) {
        const auto task = [](const char *name, const char *status) {
            return QJsonObject{{u"content"_s, QString::fromLatin1(name)}, {u"status"_s, QString::fromLatin1(status)}};
        };
        update({{u"entries"_s, QJsonArray{task("Read the code", "completed"), task("Stop at 100 degrees", "in_progress"), task("Test it", "pending")}}}, u"plan"_s);
        say(u"The kettle heats without looking at the temperature. I would stop it at 100 °C in `heat()` and then test it."_s, u"plan"_s);
    } else if (text == "steps"_L1 || text == "essay"_L1) { // What comes meanwhile is read after the step or the text, unless it is stopped
        const bool isStep = text == "steps"_L1;
        const QString id = u"s%1"_s.arg(++lastId);
        isStep ? update(step(id, u"sleep 5"_s, u"execute"_s, u"in_progress"_s), u"tool_call"_s) : say(u"About kettles"_s, u"e1"_s);
        QStringList got;
        while (got.size() < 2) {
            const QJsonObject message = read();
            if (message.value("method"_L1).toString() == "session/cancel"_L1) {
                return u"cancelled"_s;
            } else if (message.value("method"_L1).toString() == "_session/steering"_L1) {
                got.append(message["params"_L1]["prompt"_L1][0]["text"_L1].toString());
                send({{u"id"_s, message.value("id"_L1)}, {u"result"_s, QJsonObject{{u"outcome"_s, u"injected"_s}}}});
            }
        }
        if (isStep) {
            update({{u"toolCallId"_s, id}, {u"status"_s, u"completed"_s}}, u"tool_call_update"_s);
        } else {
            say(u" and tea"_s, u"e1"_s);
        }
        say(u"Read: "_s + got.join(u" + "_s), u"e2"_s);
    } else if (text == "end"_L1) {
        std::cerr << "Something went wrong" << std::endl;
        std::exit(3);
    } else {
        QStringList parts;
        for (const QJsonValue &block : blocks) {
            const QString type = block["type"_L1].toString();
            parts.append(type == "text"_L1 ? block["text"_L1].toString() : type == "image"_L1 ? block["mimeType"_L1].toString() : block["name"_L1].toString());
        }
        say(u"Got: "_s + parts.join(" + "_L1), u"m%1"_s.arg(++lastId));
    }
    return u"end_turn"_s;
}

// After the turn, as an agent in the background does
static void askLater()
{
    const QJsonObject outcome = ask(u"session/request_permission"_s, {{u"sessionId"_s, session}, {u"toolCall"_s, step(u"t6"_s, u"make"_s, u"execute"_s, u"pending"_s)},
                                                                      {u"options"_s, permissions()}}).value("outcome"_L1).toObject();
    say(u"Later: "_s + outcome.value("optionId"_L1).toString(outcome.value("outcome"_L1).toString()), u"later"_s);
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QDir own(QFileInfo(QString::fromLocal8Bit(argv[0])).path());
    QString mode = u"default"_s;
    QStringList refused; // It keeps them in the conversation, as Claude Code does
    while (true) {
        const QJsonObject message = read();
        const QString method = message.value("method"_L1).toString();
        const QJsonObject params = message.value("params"_L1).toObject();
        QJsonObject result;
        if (!message.contains("id"_L1)) {
            continue;
        } else if (method == "initialize"_L1) {
            const bool isPaid = own.exists(u"paid"_s);
            const QJsonObject about = isPaid ? QJsonObject{{u"kind"_s, u"api_key"_s}} : QJsonObject{{u"kind"_s, u"account"_s}, {u"plan"_s, u"max"_s}};
            send({{u"method"_s, u"auth/status_update"_s}, {u"params"_s, QJsonObject{{u"state"_s, u"authenticated"_s}, {u"accounts"_s, QJsonArray{
                QJsonObject{{u"label"_s, isPaid ? u"Anthropic API key"_s : u"Claude Max"_s}, {u"active"_s, true}, {u"description"_s, isPaid ? u"ANTHROPIC_API_KEY"_s : QString()},
                            {u"_meta"_s, QJsonObject{{u"claudeCode"_s, about}}}}}}}}});
            const QJsonObject sessions{{u"list"_s, QJsonObject()}, {u"close"_s, QJsonObject()}, {u"delete"_s, QJsonObject()}, {u"systemPrompt"_s, QJsonObject()}};
            result = {{u"protocolVersion"_s, own.exists(u"other"_s) ? 2 : 1}, {u"agentCapabilities"_s, QJsonObject{{u"loadSession"_s, true}, {u"quota"_s, QJsonObject()},
                {u"promptCapabilities"_s, QJsonObject{{u"image"_s, true}}}, {u"sessionCapabilities"_s, sessions}}},
                {u"_meta"_s, QJsonObject{{u"steering"_s, QJsonObject{{u"supported"_s, true}}}}}};
        } else if (method.startsWith("session/new"_L1) || method == "session/load"_L1) {
            const bool isWrong = method == "session/load"_L1 && params.value("sessionId"_L1).toString() != session;
            if (params.value("sessionId"_L1).toString() == "half"_L1) { // It fails in the middle
                for (const QString &id : {u"h1"_s, u"h2"_s}) {
                    update({{u"messageId"_s, id}, {u"content"_s, textBlock(id)}}, u"agent_message_chunk"_s, u"half"_s);
                }
            }
            if (isWrong || own.exists(u"loggedout"_s)) {
                send({{u"id"_s, message.value("id"_L1)}, {u"error"_s, QJsonObject{{u"code"_s, isWrong ? -32603 : -32000}, {u"message"_s, u"It is not there"_s}}}});
                continue;
            }
            if (method == "session/load"_L1) {
                say(u"What is 1 + 1?"_s, {}, u"user_message_chunk"_s);
                update({{u"content"_s, textBlock(u"[@a%20b.txt](file:///tmp/a%20b.txt)"_s)}}, u"user_message_chunk"_s);
                say(u"It is **2**."_s);
                say(u"Thanks"_s, {}, u"user_message_chunk"_s);
                update({{u"content"_s, textBlock(u"[Request interrupted by user]"_s)}}, u"user_message_chunk"_s);
                update(step(u"old"_s, u"Read old.txt"_s, u"read"_s, u"in_progress"_s), u"tool_call"_s); // It was ended then
                for (int i = 0; i < refused.size(); i++) {
                    update({{u"messageId"_s, u"refused%1"_s.arg(i)}, {u"content"_s, textBlock(refused[i])}}, u"user_message_chunk"_s);
                }
            }
            result = {{u"sessionId"_s, session}, {u"configOptions"_s, options(mode)}};
        } else if (method == "session/list"_L1) {
            QJsonArray sessions{
                QJsonObject{{u"sessionId"_s, session}, {u"cwd"_s, params.value("cwd"_L1)}, {u"title"_s, u"The open one"_s}},
                QJsonObject{{u"sessionId"_s, u"other"_s}, {u"cwd"_s, params.value("cwd"_L1)}, {u"title"_s, u"Why the whistle is late"_s},
                            {u"updatedAt"_s, u"2026-12-20T10:00:00Z"_s}},
                QJsonObject{{u"sessionId"_s, u"else"_s}, {u"cwd"_s, u"/somewhere/else"_s}, {u"title"_s, u"In another folder"_s}}};
            for (int i = 0; own.exists(u"many"_s) && i < 10; i++) {
                sessions.append(QJsonObject{{u"sessionId"_s, u"old%1"_s.arg(i)}, {u"cwd"_s, params.value("cwd"_L1)}, {u"title"_s, u"Old %1"_s.arg(i)},
                                            {u"updatedAt"_s, u"2026-12-1%1T10:00:00Z"_s.arg(i)}});
            }
            for (int i = sessions.size() - 1; i >= 0; i--) {
                if (own.exists(u"deleted-"_s + sessions[i]["sessionId"_L1].toString())) {
                    sessions.removeAt(i);
                }
            }
            result = {{u"sessions"_s, sessions}};
        } else if (method == "quota/status"_L1) { // More each time
            const auto meter = [](const char *name, int percent, qint64 hours, const char *window) {
                return QJsonObject{{u"label"_s, QString::fromLatin1(name)}, {u"usedPercent"_s, percent}, {u"window"_s, QString::fromLatin1(window)},
                                   {u"resetsAt"_s, QDateTime::currentDateTimeUtc().addSecs(hours * 3600).toString(Qt::ISODate)}};
            };
            static int asked = 0;
            asked++;
            const bool hasExtra = own.exists(u"extra"_s);
            result = {{u"pools"_s, QJsonArray{
                QJsonObject{{u"poolId"_s, u"plan"_s}, {u"label"_s, u"Plan usage"_s}, {u"meters"_s, QJsonArray{meter("5-hour limit", 10 + asked, 3, "PT5H"), meter("Weekly limit", 42, 100, "P7D")}}},
                QJsonObject{{u"poolId"_s, u"seven_day_fable"_s}, {u"label"_s, u"Fable weekly"_s}, {u"meters"_s, QJsonArray{meter("Weekly limit", 90, -1, "P7D")}}},
                QJsonObject{{u"poolId"_s, u"extra_usage"_s}, {u"label"_s, u"Extra usage"_s}, {u"state"_s, hasExtra ? u"available"_s : u"unavailable"_s},
                            {u"meters"_s, QJsonArray()}}}}};
        } else if (method == "_session/steering"_L1) { // It works on nothing when it is here
            result = {{u"outcome"_s, u"promptRequired"_s}};
        } else if (method == "session/delete"_L1) {
            QFile deleted(own.filePath(u"deleted-"_s + params.value("sessionId"_L1).toString())); // For the others that run too
            (void)deleted.open(QIODevice::WriteOnly);
        } else if (method == "session/set_config_option"_L1) {
            mode = params.value("value"_L1).toString();
            result = {{u"configOptions"_s, options(mode)}};
        } else if (method == "session/prompt"_L1) {
            const QJsonArray blocks = params.value("prompt"_L1).toArray();
            if (own.exists(u"refuses"_s)) {
                refused.append(blocks[0]["text"_L1].toString());
                send({{u"id"_s, message.value("id"_L1)}, {u"error"_s, QJsonObject{{u"code"_s, -32000}, {u"message"_s, u"No login"_s}}}});
                continue;
            }
            update({{u"used"_s, 25000}, {u"size"_s, 200000}}, u"usage_update"_s);
            result = {{u"stopReason"_s, prompt(blocks[0]["text"_L1].toString(), blocks)}};
            if (result["stopReason"_L1] == "logout"_L1) {
                send({{u"id"_s, message.value("id"_L1)}, {u"error"_s, QJsonObject{{u"code"_s, -32000}, {u"message"_s, u"No login"_s}}}});
                continue;
            }
        }
        send({{u"id"_s, message.value("id"_L1)}, {u"result"_s, result}});
        if (method == "session/new"_L1) {
            update({{u"availableCommands"_s, QJsonArray{QJsonObject{{u"name"_s, u"compact"_s}, {u"description"_s, u"Makes room"_s}}}}}, u"available_commands_update"_s);
        } else if (params.value("prompt"_L1)[0]["text"_L1].toString() == "wait and ask"_L1) {
            askLater();
        }
    }
}
