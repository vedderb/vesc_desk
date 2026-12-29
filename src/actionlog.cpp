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

#include "actionlog.h"
#include "config.h"
#include "version.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <optional>

using namespace Qt::StringLiterals;

namespace {

constexpr int maxFiles = 100;
constexpr qint64 maxBytes = 20 << 20; // Of all of them. The oldest ones are removed.
constexpr qint64 maxFileBytes = 5 << 20;
constexpr int cameBackMs = 30000;

QFile &logFile()
{
    static QFile file;
    return file;
}

std::optional<bool> &enabledNow()
{
    static std::optional<bool> enabled;
    return enabled;
}

QFileInfoList files() // The oldest one first
{
    return QDir(ActionLog::folder()).entryInfoList({u"*.jsonl"_s}, QDir::Files, QDir::Name);
}

void write(const QString &action, QJsonObject object)
{
    const QDateTime now = QDateTime::currentDateTime();
    object.insert(u"time"_s, now.toString(Qt::ISODateWithMs));
    object.insert(u"action"_s, action);
    logFile().write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    logFile().flush(); // So that it can be read while the program runs
}

bool open()
{
    if (logFile().isOpen()) {
        return true;
    }
    QDir().mkpath(ActionLog::folder());
    ActionLog::Size all = ActionLog::size();
    const QFileInfoList old = files();
    for (const QFileInfo &file : old) {
        if (all.count >= maxFiles || all.bytes > maxBytes) {
            QFile::remove(file.filePath());
            all.count--;
            all.bytes -= file.size();
        }
    }
    const QString name = ActionLog::folder() + QDateTime::currentDateTime().toString(u"/yyyy-MM-dd_HH-mm-ss"_s);
    for (int i = 1; i < 10; i++) {
        logFile().setFileName(name + (i > 1 ? u"_%1"_s.arg(i) : QString()) + u".jsonl"_s);
        if (logFile().open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner)) {
            write(u"start"_s, {{u"version"_s, QString::fromLatin1(buildVersion())}});
            return true;
        }
    }
    return false;
}

} // namespace

QString ActionLog::folder()
{
    return configFolder() + u"/logs"_s;
}

void ActionLog::start()
{
    logFile().close();
    enabledNow().reset();
}

bool ActionLog::isEnabled()
{
    if (!enabledNow()) {
        enabledNow() = QSettings(settingsFile(), QSettings::IniFormat).value("log"_L1, true).toBool();
    }
    return *enabledNow();
}

void ActionLog::setEnabled(bool enabled)
{
    QSettings(settingsFile(), QSettings::IniFormat).setValue("log"_L1, enabled);
    enabledNow() = enabled;
}

void ActionLog::add(const QString &action, const QJsonObject &details)
{
    if (isEnabled() && open() && logFile().size() < maxFileBytes) {
        write(action, details);
    }
}

ActionLog::Size ActionLog::size()
{
    Size size;
    const QFileInfoList list = files();
    for (const QFileInfo &file : list) {
        size.count++;
        size.bytes += file.size();
    }
    return size;
}

void ActionLog::clear()
{
    logFile().close();
    const QFileInfoList list = files();
    for (const QFileInfo &file : list) {
        QFile::remove(file.filePath());
    }
}

QString ActionLog::searchReport()
{
    QString text;
    int searches = 0, first = 0;
    const QFileInfoList list = files();
    for (const QFileInfo &info : list) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        QJsonObject search; // The one before, until it is known whether the user stayed at what it found
        auto finish = [&](bool cameBack) {
            if (search.isEmpty()) {
                return;
            }
            searches++;
            const QString result = search.value("result"_L1).toString();
            const int row = search.value("row"_L1).toInt();
            if (result == "opened"_L1 && row == 1 && !cameBack) {
                first++;
            } else {
                text += u"\n%1  “%2”: %3%4\n"_s.arg(search.value("time"_L1).toString().left(16), search.value("text"_L1).toString(),
                        result == "opened"_L1 ? u"opened number %1, %2"_s.arg(row).arg(search.value("chosen"_L1).toString())
                                              : result, cameBack ? u", but came back from it"_s : QString());
                const QJsonArray shown = search.value("shown"_L1).toArray();
                for (qsizetype i = 0; i < shown.size(); i++) {
                    text += u"    %1. %2\n"_s.arg(i + 1).arg(shown[i].toString());
                }
            }
            search = QJsonObject();
        };
        while (!file.atEnd()) {
            const QJsonObject object = QJsonDocument::fromJson(file.readLine()).object();
            const QString action = object.value("action"_L1).toString();
            const bool isSearch = action == "search"_L1;
            const bool isBack = action == "command"_L1 && object.value("name"_L1).toString().startsWith("Back"_L1);
            if (isSearch || isBack) {
                auto time = [](const QJsonObject &of) {
                    return QDateTime::fromString(of.value("time"_L1).toString(), Qt::ISODateWithMs);
                };
                finish(isBack && !search.isEmpty() && time(search).msecsTo(time(object)) < cameBackMs);
                search = isSearch ? object : QJsonObject();
            }
        }
        finish(false);
    }
    const Size all = size();
    return u"%1 logs in %2, with one JSON object in each line.\n%3 searches, and in %4 of them the first hit was opened.%5\n"_s
               .arg(all.count).arg(folder()).arg(searches).arg(first)
               .arg(text.isEmpty() ? QString() : u" The others, with what they showed:"_s) + text;
}
