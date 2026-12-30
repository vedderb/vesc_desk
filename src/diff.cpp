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

#include "diff.h"
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr int maxLineLength = 2000;
constexpr int maxLinesFile = 50000; // When one file is shown
constexpr int maxLinesFileInAll = 2000; // For each file when all of them are shown
constexpr int maxLinesAll = 30000;
constexpr int maxLinesWholeFile = 200000;
constexpr qint64 maxBytes = 32 << 20;
constexpr qsizetype longestCommand = 20000; // Of the names in one, in characters

DiffLine infoLine(const QString &text)
{
    DiffLine line;
    line.kind = DiffLine::Info;
    line.text = text;
    return line;
}

// One line of the diff has to be one line in the view, so characters that the view sees as the end of a line are replaced.
// A carriage return at the end is left for finishFile.
QString cleanText(const QByteArray &bytes)
{
    bool cr = bytes.endsWith('\r');
    bool cut = bytes.size() > maxLineLength;
    QString text = QString::fromUtf8(bytes.left(cut ? maxLineLength : bytes.size() - cr));
    for (QChar &c : text) {
        ushort u = c.unicode();
        if ((u < 0x20 && u != '\t') || u == 0x2028 || u == 0x2029 || u == 0xfdd0 || u == 0xfdd1) {
            c = u < 0x20 ? QChar(0x2400 + u) : QChar(0xfffd);
        }
    }
    if (cut) {
        text += u" … (%1 more characters)"_s.arg(QLocale().toString(bytes.size() - maxLineLength));
    }
    return cr ? text + u'\r' : text;
}

// Names with characters such as tabs and quotes are in quotes, and written as in C
QByteArray unquote(const QByteArray &name)
{
    if (!name.startsWith('"')) {
        return name;
    }
    static const QByteArray codes("abtnvfr"); // 7 to 13
    QByteArray out;
    for (qsizetype i = 1; i < name.size() && name[i] != '"'; i++) {
        if (name[i] != '\\' || i + 1 >= name.size()) {
            out += name[i];
        } else if (name[++i] >= '0' && name[i] <= '3') {
            out += char(name.mid(i, 3).toInt(nullptr, 8));
            i += 2;
        } else {
            qsizetype code = codes.indexOf(name[i]);
            out += code < 0 ? name[i] : char(7 + code);
        }
    }
    return out;
}

void markDifference(DiffLine &removed, DiffLine &added)
{
    const QString &a = removed.text;
    const QString &b = added.text;
    qsizetype shortest = std::min(a.size(), b.size());
    qsizetype start = 0, end = 0;
    while (start < shortest && a[start] == b[start]) {
        start++;
    }
    while (end < shortest - start && a[a.size() - 1 - end] == b[b.size() - 1 - end]) {
        end++;
    }
    if (start + end < shortest / 3) {
        return; // It is another line, and not the same one with a change
    }
    removed.markStart = added.markStart = int(start);
    removed.markLength = int(a.size() - start - end);
    added.markLength = int(b.size() - start - end);
}

void finishFile(QList<DiffLine> &lines)
{
    // Line ends with a carriage return are only shown when they are a part of the change
    bool with = false, without = false;
    for (const DiffLine &line : std::as_const(lines)) {
        if (line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            (line.text.endsWith(u'\r') ? with : without) = true;
        }
    }
    for (DiffLine &line : lines) {
        if (line.text.endsWith(u'\r')) {
            line.text.chop(1);
            if (with && without && line.kind != DiffLine::Context) {
                line.text += QChar(0x240d);
            }
        }
    }

    // When as many lines were added as removed the first one belongs to the first one and so on
    for (qsizetype i = 0; i < lines.size();) {
        qsizetype removed = i;
        while (removed < lines.size() && lines[removed].kind == DiffLine::Removed) {
            removed++;
        }
        qsizetype added = removed;
        while (added < lines.size() && lines[added].kind == DiffLine::Added) {
            added++;
        }
        qsizetype count = removed - i;
        if (count > 0 && count == added - removed) {
            for (qsizetype j = 0; j < count; j++) {
                markDifference(lines[i + j], lines[removed + j]);
            }
        }
        i = std::max(added, i + 1);
    }
}

// The lines of a file, all of them of the same kind
QList<DiffLine> linesOf(const QByteArray &data, DiffLine::Kind kind, int maxLines, bool cut, qint64 size)
{
    QList<DiffLine> lines;
    if (data.left(8000).contains('\0')) {
        return {infoLine(u"Binary file, %1"_s.arg(QLocale().formattedDataSize(size)))};
    } else if (data.isEmpty()) {
        return {infoLine(u"Empty file"_s)};
    }
    int number = 0;
    for (qsizetype pos = 0; pos < data.size();) {
        if (number == maxLines) {
            cut = true;
            break;
        }
        qsizetype end = data.indexOf('\n', pos);
        if (end < 0) {
            end = data.size();
        }
        DiffLine line;
        line.kind = kind;
        line.newNumber = ++number;
        line.text = cleanText(data.mid(pos, end - pos));
        lines.append(line);
        pos = end + 1;
    }
    finishFile(lines);
    if (cut) {
        lines.append(infoLine(u"The rest of the file is not shown, as it is very long"_s));
    }
    return lines;
}

QList<DiffLine> readFile(const QString &path, DiffLine::Kind kind, int maxLines)
{
    QFileInfo info(path);
    if (info.isSymLink()) {
        return QList<DiffLine>{infoLine(u"Symbolic link"_s)} + linesOf(info.readSymLink().toUtf8(), kind, maxLines, false, 0);
    }
    if (info.isDir()) { // Such as a submodule
        return {infoLine(u"This is a folder. When it is a submodule, add it to the tab to see what is in it."_s)};
    }
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
        return {infoLine(info.exists() ? u"The file can not be read"_s : u"The file does not exist"_s)};
    }
    const QByteArray data = file.read(maxBytes);
    return linesOf(data, kind, maxLines, !file.atEnd(), info.size());
}

// Sets what the highlighting needs. The lines before and after the change are followed separately.
void setLanguage(QList<DiffLine> &lines, const QString &path)
{
    const Language language = languageOf(path);
    if (language == Language::None) {
        return;
    }
    quint8 oldState = 0, newState = 0;
    for (qsizetype i = 0; i < lines.size(); i++) {
        DiffLine &line = lines[i];
        if (line.kind == DiffLine::Hunk) {
            QList<QStringView> hunk;
            for (qsizetype j = i + 1; j < lines.size() && lines[j].kind != DiffLine::Hunk; j++) {
                hunk.append(lines[j].text);
            }
            oldState = newState = guessState(language, hunk);
        } else if (line.kind == DiffLine::Context || line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            const bool removed = line.kind == DiffLine::Removed;
            line.language = language;
            line.state = removed ? oldState : newState;
            const quint8 next = highlightLine(language, line.text, line.state);
            if (line.kind != DiffLine::Added) {
                oldState = removed ? next : highlightLine(language, line.text, oldState);
            }
            if (!removed) {
                newState = next;
            }
        }
    }
}

void addFile(Diff &diff, const QString &path, QList<DiffLine> lines, bool withHeader)
{
    if (withHeader) {
        DiffLine header;
        header.kind = DiffLine::File;
        header.text = path;
        diff.lines.append(header);
    }
    setLanguage(lines, path);
    diff.lines += lines;
}

QStringList diffArguments(const QString &command)
{
    return {command, u"-p"_s, u"-M"_s, u"--no-color"_s, u"--no-ext-diff"_s, u"--no-textconv"_s, u"--submodule=short"_s,
            u"--src-prefix=a/"_s, u"--dst-prefix=b/"_s};
}

// What the file was called before the commit, when it was renamed in it. git does not find that when it only looks at the new
// name, and --follow also says it of new files that look like another one.
QString nameBefore(const DiffRequest &request, const CancelFlag &cancel)
{
    const GitResult result = runGit(request.path, {u"show"_s, u"--format="_s, u"--diff-merges=first-parent"_s, u"-M"_s, u"--diff-filter=R"_s,
                                                   u"--name-status"_s, u"-z"_s, u"--end-of-options"_s, request.commit, u"--"_s}, cancel, maxBytes);
    const QList<QByteArray> fields = result.out.split('\0'); // Rename, old name, new name
    for (qsizetype i = 0; i + 2 < fields.size(); i += 3) {
        if (fields[i + 2] == request.file.toUtf8()) {
            return QString::fromUtf8(fields[i + 1]);
        }
    }
    return QString();
}

Diff readCommit(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff;
    QStringList args = diffArguments(u"show"_s) + QStringList{u"--diff-merges=first-parent"_s,
                       u"--date=format:%Y-%m-%d %H:%M"_s, request.file.isEmpty() ? u"--format=format:%h  %s%n%an, %ad%n%+b%x00"_s : u"--format=format:%h  %s%n%an, %ad%x00"_s,
                       u"--end-of-options"_s, request.commit, u"--"_s};
    if (!request.file.isEmpty()) {
        args.append(request.file);
        if (const QString before = nameBefore(request, cancel); !before.isEmpty()) {
            args.append(before); // Or it is all new
        }
    } else if (!request.folder.isEmpty()) {
        args.append(request.folder);
    }
    const GitResult result = runGit(request.path, args, cancel, maxBytes);
    const qsizetype end = result.out.indexOf('\0');
    if (!result.ok || end < 0) {
        diff.error = !result.ok ? result.error : request.file.isEmpty() && !request.folder.isEmpty()
                     ? u"%1 changes nothing in %2"_s.arg(request.commit, request.folder)
                     : u"%1 is not a commit, or does not change this file"_s.arg(request.commit);
        return diff;
    }
    const auto head = result.out.left(end).trimmed().split('\n');
    for (const QByteArray &row : head) {
        diff.lines.append(infoLine(cleanText(row)));
    }
    const auto files = parseDiff(result.out.mid(end + 1), request.file.isEmpty() ? maxLinesFileInAll : maxLinesFile);
    QStringList names = files.keys();
    names.sort();
    for (const QString &name : std::as_const(names)) {
        if (diff.lines.size() > maxLinesAll && request.file.isEmpty()) {
            diff.lines.append(infoLine(u"The rest is not shown, as there are very many changes"_s));
            break;
        }
        addFile(diff, name, files[name], request.file.isEmpty());
    }
    return diff;
}

Diff readWholeFile(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff;
    QList<DiffLine> lines;
    if (!request.commit.isEmpty()) {
        const GitResult result = runGit(request.path, {u"show"_s, u"--no-textconv"_s, u"--end-of-options"_s,
                                                       request.commit + u':' + request.file}, cancel, maxBytes);
        if (!result.ok) {
            diff.error = result.error;
            return diff;
        }
        lines = linesOf(result.out, DiffLine::Context, maxLinesWholeFile, result.truncated, result.out.size());
    } else {
        lines = readFile(request.path + u'/' + request.file, DiffLine::Context, maxLinesWholeFile);
        for (const FileChange &file : request.files) {
            if (file.status == '?' || file.status == 'D' || file.binary) {
                continue;
            }
            const QStringList names = file.oldPath.isEmpty() ? QStringList{file.path} : QStringList{file.path, file.oldPath};
            const GitResult result = runGitOnFiles(request.path, diffArguments(u"diff"_s)
                                                   + QStringList{u"-U0"_s, request.against, u"--"_s} + names, cancel, maxBytes);
            const auto files = parseDiff(result.out, maxLinesFile);
            const auto changes = files.value(file.path);
            for (const DiffLine &change : changes) {
                if (change.kind == DiffLine::Added && change.newNumber <= lines.size()) {
                    lines[change.newNumber - 1].changed = true;
                }
            }
        }
    }
    addFile(diff, request.file, lines, false);
    return diff;
}

Diff readChanges(const DiffRequest &request, const CancelFlag &cancel);

void addNote(Diff &diff, const DiffRequest &request)
{
    int first = -1;
    if (request.firstLine > 0) {
        for (qsizetype i = 0; i < diff.lines.size(); i++) {
            DiffLine &line = diff.lines[i];
            if (line.newNumber >= request.firstLine && line.newNumber <= std::max(request.firstLine, request.lastLine)) {
                line.marked = true;
                first = first < 0 ? int(i) : first;
            }
        }
    }

    // Long notes are cut into lines of a length that can be read
    QList<DiffLine> notes;
    const auto paragraphs = request.note.trimmed().split(u'\n');
    for (const QString &paragraph : paragraphs) {
        QString row;
        const auto words = paragraph.split(u' ');
        for (const QString &word : words) {
            if (!row.isEmpty() && row.size() + word.size() > 76) {
                notes.append(infoLine(row));
                row.clear();
            }
            row += (row.isEmpty() ? QString() : u" "_s) + cleanText(word.toUtf8());
        }
        notes.append(infoLine(row));
    }
    if (!request.note.trimmed().isEmpty()) {
        for (qsizetype i = 0; i < notes.size(); i++) {
            notes[i].kind = DiffLine::Note;
            notes[i].text.remove(u'\r');
            diff.lines.insert(std::max(first, 0) + i, notes[i]);
        }
    }
}

} // namespace

QHash<QString, QList<DiffLine>> parseDiff(const QByteArray &data, int maxLines)
{
    QHash<QString, QList<DiffLine>> files;
    QList<DiffLine> lines;
    QString name, oldName, oldMode;
    int oldNumber = 0, newNumber = 0;
    int oldLeft = 0, newLeft = 0; // Lines left in the hunk. Without them a removed line can look like a header.
    bool cut = false;

    auto finish = [&]() {
        if (!name.isEmpty()) {
            finishFile(lines);
            if (cut) {
                lines.append(infoLine(u"The rest is not shown, as there are very many changes"_s));
            }
            files[name] += lines;
        }
        lines.clear();
        name.clear();
        cut = false;
    };

    for (qsizetype pos = 0; pos < data.size();) {
        qsizetype end = data.indexOf('\n', pos);
        if (end < 0) {
            end = data.size();
        }
        const QByteArray row = QByteArray::fromRawData(data.constData() + pos, end - pos);
        pos = end + 1;

        if (oldLeft > 0 || newLeft > 0 || row.startsWith('\\')) {
            DiffLine line;
            char sign = row.isEmpty() ? ' ' : row.at(0);
            if (sign == '\\') {
                line = infoLine(u"No line end at the end of the file"_s);
            } else {
                if (sign == '+') {
                    line.kind = DiffLine::Added;
                } else if (sign == '-') {
                    line.kind = DiffLine::Removed;
                }
                if (sign != '+') {
                    line.oldNumber = oldNumber++;
                    oldLeft--;
                }
                if (sign != '-') {
                    line.newNumber = newNumber++;
                    newLeft--;
                }
            }
            if (lines.size() >= maxLines) {
                cut = true;
                continue;
            }
            if (sign != '\\') {
                line.text = cleanText(row.mid(1));
            }
            lines.append(line);
        } else if (row.startsWith("diff --git ")) {
            finish();
            // a/name b/name, where both names are the same unless a line that says that it was renamed comes after this
            const QByteArray names = row.mid(11);
            name = QString::fromUtf8(names.startsWith('"') ? unquote(names).mid(2) : names.mid(2, (names.size() - 5) / 2));
        } else if (row.startsWith("rename from ") || row.startsWith("copy from ")) {
            oldName = QString::fromUtf8(unquote(row.mid(row.indexOf(" from ") + 6)));
        } else if (row.startsWith("rename to ") || row.startsWith("copy to ")) {
            name = QString::fromUtf8(unquote(row.mid(row.indexOf(" to ") + 4)));
            lines.append(infoLine((row.startsWith('r') ? u"Renamed from %1"_s : u"Copied from %1"_s).arg(oldName)));
        } else if (row.startsWith("old mode ")) {
            oldMode = QString::fromUtf8(row.mid(9));
        } else if (row.startsWith("new mode ")) {
            lines.append(infoLine(u"Mode changed from %1 to %2"_s.arg(oldMode, QString::fromUtf8(row.mid(9)))));
        } else if (row.startsWith("Binary files ")) {
            lines.append(infoLine(u"Binary file"_s));
        } else if (row.startsWith("@@ -")) { // @@ -1,2 +3,4 @@, where ,2 and ,4 are left out when they are 1
            const QList<QByteArray> parts = row.split(' ');
            auto parse = [&](int part, int &number, int &count) {
                const QList<QByteArray> numbers = parts.value(part).mid(1).split(',');
                number = numbers[0].toInt();
                count = numbers.size() > 1 ? numbers[1].toInt() : 1;
            };
            parse(1, oldNumber, oldLeft);
            parse(2, newNumber, newLeft);
            if (!cut) {
                DiffLine line;
                line.kind = DiffLine::Hunk;
                line.text = cleanText(row).trimmed();
                lines.append(line);
            }
        }
    }
    finish();
    return files;
}

Diff readDiff(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff = request.wholeFile ? readWholeFile(request, cancel)
              : !request.commit.isEmpty() ? readCommit(request, cancel) : readChanges(request, cancel);
    if (diff.error.isEmpty()) {
        addNote(diff, request);
    }
    return diff;
}

namespace {

Diff readChanges(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff;
    QList<FileChange> files = request.files;
    if (request.withHeaders) {
        std::sort(files.begin(), files.end(), [](const FileChange &a, const FileChange &b) { return a.path < b.path; });
    }

    // Leave out what is too large before git makes it
    int maxLines = request.withHeaders ? maxLinesFileInAll : maxLinesFile;
    int total = 0;
    QSet<QString> leftOut;
    QList<QStringList> names; // For one git each, as Windows does not take more in one command
    qsizetype length = longestCommand;
    for (const FileChange &file : std::as_const(files)) {
        int count = std::max(file.added, 0) + std::max(file.removed, 0);
        const bool isLarge = file.status == '?' && file.added < 0 && !file.binary && file.size > maxCountSize; // Its lines were not counted
        if (request.withHeaders && (isLarge || count > maxLines || total + count > maxLinesAll)) {
            leftOut.insert(file.path);
            continue;
        }
        total += count;
        if (file.status != '?') {
            if (length >= longestCommand) {
                names.append(QStringList());
                length = 0;
            }
            names.last().append(file.path);
            if (!file.oldPath.isEmpty()) {
                names.last().append(file.oldPath);
            }
            length += file.path.size() + file.oldPath.size() + 6; // With quotes and spaces
        }
    }

    QHash<QString, QList<DiffLine>> parsed;
    bool truncated = false;
    for (const QStringList &some : std::as_const(names)) {
        const GitResult result = runGitOnFiles(request.path, diffArguments(u"diff"_s) + QStringList{request.against, u"--"_s} + some,
                                               cancel, maxBytes);
        if (!result.ok) {
            diff.error = result.error;
            return diff;
        }
        // The headers of the hunks count too
        parsed.insert(parseDiff(result.out, request.withHeaders ? 2 * maxLines : maxLines));
        truncated = truncated || result.truncated;
    }

    for (const FileChange &file : std::as_const(files)) {
        if (cancel && *cancel) {
            break;
        }
        QList<DiffLine> lines;
        if (file.path.contains(QChar::ReplacementCharacter)) {
            lines.append(infoLine(u"The name of this file is not UTF-8, so its changes can not be shown"_s));
        } else if (leftOut.contains(file.path)) {
            const QString count = QLocale().toString(std::max(file.added, 0) + std::max(file.removed, 0));
            lines.append(infoLine(file.added < 0 ? u"A large file. Select it to see it."_s
                                                 : u"%1 changed lines. Select the file to see them."_s.arg(count)));
        } else if (file.status == '?') {
            lines = readFile(request.path + u'/' + file.path, DiffLine::Added, maxLines);
        } else {
            lines = parsed.take(file.path);
            if (lines.isEmpty() && truncated) {
                lines.append(infoLine(u"Not shown, as there are very many changes. Select the file to see them."_s));
            } else if (lines.isEmpty() && file.status == 'A') {
                lines.append(infoLine(u"Empty file"_s));
            }
        }
        addFile(diff, file.path, lines, request.withHeaders);
    }
    return diff;
}

} // namespace
