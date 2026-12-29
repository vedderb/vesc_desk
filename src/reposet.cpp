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
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 maxSize = 1 << 20;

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
            inItem = !address.match(link).hasMatch() && !QFileInfo(path).isFile()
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
            *error = before.errorString();
            return false;
        }
        text = before.readAll();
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
        text += u"- [%1](%2)%3\n"_s.arg(repo.path.section(u'/', -1), link,
                                         repo.about.isEmpty() ? QString() : u": "_s + repo.about).toUtf8();
    }
    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}
