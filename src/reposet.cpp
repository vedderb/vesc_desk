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

#include "reposet.h"
#include <QCoreApplication>
#include "config.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 maxSize = 1 << 20;

// For what is around the folder that the program was started from, which can be the home folder
constexpr int levelsDown = 3;
constexpr int levelsUp = 3;
constexpr int maxFolders = 3000;
constexpr int maxFindMs = 2000;

QString toPath(const QString &link, const QDir &folder)
{
    QString path = QUrl::fromPercentEncoding(link.toUtf8());
    if (path.startsWith("file://"_L1)) {
        path = QUrl(link).toLocalFile();
    } else if (path == "~"_L1 || path.startsWith("~/"_L1)) {
        path = QDir::homePath() + path.mid(1);
    }
    return QDir::cleanPath(folder.absoluteFilePath(path));
}

} // namespace

bool isNetworkPath(const QString &path)
{
    const QString local = QDir::fromNativeSeparators(path.startsWith("file:"_L1) ? QUrl(path).toLocalFile() : path);
    return local.startsWith("//"_L1) || local.startsWith("\\\\"_L1);
}

bool isMarkdown(const QString &file)
{
    return file.endsWith(".md"_L1, Qt::CaseInsensitive) || file.endsWith(".markdown"_L1, Qt::CaseInsensitive);
}

RepoSet readRepoSet(const QString &fileName)
{
    RepoSet set;
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly)) {
        return set;
    }
    const QDir folder = QFileInfo(fileName).absoluteDir();
    // [name](folder), [name](<folder with spaces>) or `folder`
    static const QRegularExpression item(u"^\\s*[-*+]\\s+(?:\\[[^\\]]*\\]\\((?:<([^>]+)>|([^)\\s]+))\\)|`([^`]+)`)\\s*[:–—-]?\\s*(.*)$"_s);
    static const QRegularExpression address(u"^(?!file:)[a-z][a-z0-9+.-]+:|^#"_s, QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = QString::fromUtf8(file.read(maxSize)).split(u'\n');
    bool inItem = false;
    bool inCode = false;
    for (const QString &line : lines) {
        const QString text = line.trimmed();
        if (text.startsWith("```"_L1)) {
            inCode = !inCode;
        }
        if (inCode) {
            inItem = false;
            continue;
        }
        const QRegularExpressionMatch match = item.match(line);
        if (match.hasMatch()) {
            const QString link = match.captured(1) + match.captured(2) + match.captured(3);
            const QString path = toPath(link, folder);
            // Links to other files and to web pages are not repositories. A folder that is missing is shown as an error.
            inItem = !address.match(link).hasMatch() && !isNetworkPath(QUrl::fromPercentEncoding(link.toUtf8())) && !QFileInfo(path).isFile()
                     && (match.capturedLength(3) == 0 || QFileInfo(path).isDir());
            if (inItem) {
                set.repos.append({path, match.captured(4).trimmed()});
            }
        } else if (inItem && !text.isEmpty() && line.at(0).isSpace()) { // The item goes on
            QString &about = set.repos.last().about;
            about += (about.isEmpty() ? QString() : u" "_s) + text;
        } else {
            inItem = false;
            if (set.title.isEmpty() && text.startsWith("# "_L1)) {
                set.title = text.mid(2).trimmed();
            }
        }
    }
    return set;
}

bool addToRepoSet(const QString &fileName, const QList<RepoSet::Entry> &repos, QString *error)
{
    const QFileInfo info(fileName);
    QByteArray text;
    QFile before(fileName);
    if (info.exists()) {
        if (!before.open(QIODevice::ReadOnly) || before.size() > maxSize) {
            *error = before.isOpen() ? QCoreApplication::translate("RepoSet", "The file is too large") : before.errorString();
            return false;
        }
        text = before.readAll();
        before.close(); // Windows does not replace it otherwise
        text += text.isEmpty() || text.endsWith('\n') ? "" : "\n";
    } else {
        text = u"# %1\n\nThese repositories belong together. RepoWatch opens them from this file. The text after a link says "
               "what the\nrepository is, for you and for agents.\n\n"_s.arg(info.completeBaseName()).toUtf8();
    }
    const QList<RepoSet::Entry> known = readRepoSet(fileName).repos;
    for (const RepoSet::Entry &repo : repos) {
        if (std::any_of(known.cbegin(), known.cend(), [&](const RepoSet::Entry &other) { return other.path == repo.path; })) {
            continue;
        }
        const QString path = info.absoluteDir().relativeFilePath(repo.path);
        static const QRegularExpression special(u"[\\s()%]"_s);
        const QString link = path.contains(special) ? u'<' + QString(path).replace(u'%', "%25"_L1) + u'>' : path;
        static const QRegularExpression brackets(u"[\\[\\]]"_s);
        text += u"- [%1](%2)%3\n"_s.arg(repo.path.section(u'/', -1).remove(brackets), link,
                                         repo.about.isEmpty() ? QString() : u": "_s + repo.about).toUtf8();
    }
    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

QList<RepoSetFile> findRepoSets(const QString &folder, const CancelFlag &cancel)
{
    QElapsedTimer timer;
    timer.start();
    auto stopped = [&]() { return (cancel && *cancel) || timer.elapsed() > maxFindMs; };

    QList<RepoSetFile> sets;
    QSet<QString> known;
    auto check = [&](const QFileInfo &file) {
        const QString path = file.canonicalFilePath();
        if (path.isEmpty() || file.size() > maxSize || known.contains(path)) {
            return;
        }
        known.insert(path);
        const RepoSet set = readRepoSet(path);
        // Other pages have lists with links to folders too, but not to repositories
        const bool isSet = std::any_of(set.repos.cbegin(), set.repos.cend(), [](const RepoSet::Entry &repo) {
            return QFileInfo::exists(repo.path + "/.git"_L1);
        });
        if (isSet) {
            sets.append({path, path, set.title.isEmpty() ? file.completeBaseName() : set.title, int(set.repos.size()),
                         file.lastModified().toMSecsSinceEpoch()});
        }
    };
    auto checkFolder = [&](const QDir &dir) {
        const QFileInfoList files = dir.entryInfoList({u"*.md"_s}, QDir::Files);
        for (const QFileInfo &file : files) {
            check(file);
        }
    };

    const QFileInfoList opened = QDir(configFolder() + "/tabs"_L1).entryInfoList({u"*.repowatch"_s}, QDir::Files);
    for (const QFileInfo &file : opened) {
        QSettings state(file.filePath(), QSettings::IniFormat);
        const QString set = state.value("set"_L1).toString();
        const int count = state.beginReadArray("repositories"_L1);
        state.setArrayIndex(0);
        const QString first = state.value("path"_L1).toString();
        state.endArray();
        if (!set.isEmpty()) {
            check(QFileInfo(set));
        } else if (count > 0 && QFileInfo(first).isDir()) { // Only a folder was opened
            sets.append({file.filePath(), first, state.value("name"_L1, state.value("title"_L1)).toString(), count,
                         file.lastModified().toMSecsSinceEpoch()});
        }
    }

    QDir above(folder);
    for (int i = 0; i < levelsUp && above.cdUp() && !stopped(); i++) {
        checkFolder(above);
    }
    QStringList level{folder};
    int count = 0;
    for (int depth = 0; depth <= levelsDown && !level.isEmpty(); depth++) {
        QStringList next;
        for (const QString &path : std::as_const(level)) {
            if (stopped() || count++ > maxFolders) {
                break;
            }
            const QDir dir(path);
            checkFolder(dir);
            const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks); // Not hidden ones
            for (const QString &name : names) {
                if (name != "node_modules"_L1 && !name.startsWith("build"_L1)) {
                    next.append(dir.filePath(name));
                }
            }
        }
        level = next;
    }

    std::sort(sets.begin(), sets.end(), [](const RepoSetFile &a, const RepoSetFile &b) { return a.changed > b.changed; });
    return sets;
}
