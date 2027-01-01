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

#include "tokencost.h"
#include <QByteArrayMatcher>
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <fstream>
#include <string>

using namespace Qt::StringLiterals;

// The files are not documented and can change with any version of Claude Code. Nothing is told when they do not look as expected,
// as a wrong number is worse than none.
TokenCost readTokenCost(const QString &claudeFolder, const QByteArray &prices, const QDateTime &now)
{
    struct Price {
        double above, input, output, cacheRead, cacheWrite, cacheWriteHour;
    };
    TokenCost result;
    result.isRead = true;
    QHash<QString, QList<Price>> models;
    for (const QByteArray &line : prices.split('\n')) {
        const QStringList parts = QString::fromUtf8(line).simplified().split(u' ');
        if (parts[0] == "checked"_L1) {
            result.checked = QDate::fromString(parts.value(1), Qt::ISODate);
        } else if (parts.size() == 7 && parts[0] != "#"_L1) {
            models[parts[0]].append({parts[1].toDouble(), parts[2].toDouble(), parts[3].toDouble(), parts[4].toDouble(), parts[5].toDouble(), parts[6].toDouble()});
        }
    }

    struct Answer {
        QDateTime time;
        QString model;
        double cost;
    };
    // An answer has a line for each of its parts, and all of them again in a copy of the conversation. The last one has all tokens.
    QHash<QString, Answer> answers;
    const QDateTime dayAgo = now.addDays(-1), monthAgo = now.addDays(-30);
    const QByteArrayMatcher hasUsage("\"usage\"");
    static const QRegularExpression date(u"-\\d{8}$"_s);
    QDirIterator files(claudeFolder + u"/projects"_s, {u"*.jsonl"_s}, QDir::Files, QDirIterator::Subdirectories);
    std::string line;
    while (files.hasNext()) {
        const QFile path(files.next());
        if (files.fileInfo().lastModified() < monthAgo) {
            continue;
        }
        std::ifstream file(path.filesystemFileName(), std::ios::binary); // Lines can be megabytes, and QFile takes four times as long for them
        while (std::getline(file, line)) {
            if (hasUsage.indexIn(line.data(), qsizetype(line.size())) < 0) {
                continue; // Most of them, and much faster than to parse it
            }
            const QJsonObject entry = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
            const QJsonObject message = entry["message"_L1].toObject(), usage = message["usage"_L1].toObject();
            QString model = message["model"_L1].toString();
            if (entry["type"_L1].toString() != "assistant"_L1 || model.startsWith(u'<')) {
                continue; // Such as <synthetic>, which Claude Code wrote itself
            }
            const QDateTime time = QDateTime::fromString(entry["timestamp"_L1].toString(), Qt::ISODate);
            const QJsonValue input = usage["input_tokens"_L1], output = usage["output_tokens"_L1], cacheRead = usage["cache_read_input_tokens"_L1];
            const QJsonValue cacheWrite = usage["cache_creation_input_tokens"_L1];
            if (!time.isValid() || model.isEmpty() || !input.isDouble() || !output.isDouble() || !cacheRead.isDouble() || !cacheWrite.isDouble()) {
                return {.isRead = true, .checked = result.checked};
            }
            if (time < monthAgo) {
                continue;
            }
            model.remove(date);
            const double hour = usage["cache_creation"_L1]["ephemeral_1h_input_tokens"_L1].toDouble();
            const double prompt = input.toDouble() + cacheRead.toDouble() + cacheWrite.toDouble();
            double cost = 0;
            for (const Price &price : models.value(model)) {
                if (prompt >= price.above) {
                    cost = (input.toDouble() * price.input + output.toDouble() * price.output + cacheRead.toDouble() * price.cacheRead
                            + (cacheWrite.toDouble() - hour) * price.cacheWrite + hour * price.cacheWriteHour) / 1e6;
                }
            }
            if (usage["speed"_L1].toString() == "fast"_L1) {
                cost *= 2; // For all models that have it
            }
            answers[message["id"_L1].toString() + entry["requestId"_L1].toString()] = {time, model, cost};
        }
    }

    for (const Answer &answer : std::as_const(answers)) {
        if (!models.contains(answer.model)) {
            if (!result.withoutPrice.contains(answer.model)) {
                result.withoutPrice.append(answer.model);
            }
            continue;
        }
        result.month += answer.cost;
        result.day += answer.time >= dayAgo ? answer.cost : 0;
        result.since = result.since.isValid() ? qMin(result.since, answer.time) : answer.time;
    }
    result.withoutPrice.sort();
    return result;
}
