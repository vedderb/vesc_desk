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

#include "diff.h"
#include "symbols.h"
#include "textchanges.h"
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>
#include <QPainter>
#include <QSvgRenderer>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr int linesAround = 3; // Before and after a change
constexpr int maxLineLength = 2000;
constexpr int maxLinesFile = 50000; // When one file is shown
constexpr int maxLinesFileInAll = 2000; // For each file when all of them are shown
constexpr int maxLinesAll = 30000;
constexpr int maxLinesWholeFile = 200000;
constexpr qint64 maxBytes = 32 << 20;
constexpr qint64 maxPageBytes = 2 << 20; // Making a page takes longer than showing its text
constexpr qint64 maxPictureBytes = 50 << 20;
constexpr qsizetype maxWrapped = 1000 * 1000; // Characters. Where the lines of a longer text break would take too long.
constexpr int maxPictureSide = 4000; // As more is not seen on a screen
constexpr int drawingSide = 2000; // So that a drawing is sharp when it has all of the window
constexpr qsizetype longestCommand = 20000; // Of the names in one, in characters

const QString noLineEnd = u"No line end at the end of the file"_s;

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

// Words, spaces in a row, and all other characters one by one
QList<QStringView> tokensOf(const QString &text)
{
    const auto isWord = [](QChar c) { return c.isLetterOrNumber() || c == u'_'; };
    QList<QStringView> tokens;
    for (qsizetype i = 0; i < text.size();) {
        qsizetype end = i + 1;
        if (isWord(text[i]) || text[i].isSpace()) {
            const bool word = isWord(text[i]);
            while (end < text.size() && (word ? isWord(text[end]) : text[end].isSpace())) {
                end++;
            }
        }
        tokens.append(QStringView(text).mid(i, end - i));
        i = end;
    }
    return tokens;
}

void markDifference(DiffLine &removed, DiffLine &added)
{
    constexpr qsizetype maxTable = 250000;
    const QList<QStringView> a = tokensOf(removed.text), b = tokensOf(added.text);
    const qsizetype shortest = std::min(a.size(), b.size());
    qsizetype start = 0, end = 0;
    while (start < shortest && a[start] == b[start]) {
        start++;
    }
    while (end < shortest - start && a[a.size() - 1 - end] == b[b.size() - 1 - end]) {
        end++;
    }

    // The most that the rest has in common. When it is very long all of it is different.
    const qsizetype rows = a.size() - start - end, columns = b.size() - start - end;
    QList<bool> sameA(rows, false), sameB(columns, false);
    if (rows > 0 && columns > 0 && rows * columns < maxTable) {
        QList<int> table((rows + 1) * (columns + 1), 0);
        const auto at = [&](qsizetype i, qsizetype j) -> int & { return table[i * (columns + 1) + j]; };
        for (qsizetype i = rows - 1; i >= 0; i--) {
            for (qsizetype j = columns - 1; j >= 0; j--) {
                at(i, j) = a[start + i] == b[start + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            }
        }
        for (qsizetype i = 0, j = 0; i < rows && j < columns;) {
            if (a[start + i] == b[start + j]) {
                sameA[i++] = sameB[j++] = true;
            } else if (at(i + 1, j) >= at(i, j + 1)) {
                i++;
            } else {
                j++;
            }
        }
    }

    const auto mark = [start](DiffLine &line, const QList<QStringView> &tokens, const QList<bool> &same) {
        bool goesOn = false;
        for (qsizetype i = 0; i < same.size(); i++) {
            const QStringView token = tokens[start + i];
            // A space between two marks is a part of them
            const bool between = same[i] && goesOn && token[0].isSpace() && i + 1 < same.size() && !same[i + 1];
            if (same[i] && !between) {
                goesOn = false;
                continue;
            }
            const int from = int(token.data() - line.text.constData());
            if (goesOn) {
                line.marks.last().length = from + int(token.size()) - line.marks.last().start;
            } else {
                line.marks.append({from, int(token.size())});
            }
            goesOn = true;
        }
    };
    mark(removed, a, sameA);
    mark(added, b, sameB);
}

// Finds the lines that are the same one with a change, when some of the others are new or gone
void markBlock(QList<DiffLine> &lines, qsizetype first, qsizetype removed, qsizetype added)
{
    constexpr qsizetype maxPairs = 10000;
    constexpr float leastSame = 0.4f;
    if (removed == 0 || added == 0 || removed * added > maxPairs) {
        return;
    }
    QList<QList<size_t>> words(removed + added);
    for (qsizetype i = 0; i < words.size(); i++) {
        const auto tokens = tokensOf(lines[first + i].text);
        for (const QStringView token : tokens) {
            if (!token[0].isSpace()) {
                words[i].append(qHash(token));
            }
        }
        std::sort(words[i].begin(), words[i].end());
    }
    // From 0 to 1
    const auto similarity = [&](qsizetype i, qsizetype j) {
        const QList<size_t> &a = words[i], &b = words[removed + j];
        qsizetype same = 0;
        for (qsizetype x = 0, y = 0; x < a.size() && y < b.size();) {
            same += a[x] == b[y];
            const bool next = a[x] <= b[y];
            y += b[y] <= a[x];
            x += next;
        }
        const float value = a.isEmpty() || b.isEmpty() ? 0 : 2.0f * float(same) / float(a.size() + b.size());
        return value < leastSame ? 0 : value;
    };
    QList<float> table((removed + 1) * (added + 1), 0), similar(removed * added);
    const auto at = [&](qsizetype i, qsizetype j) -> float & { return table[i * (added + 1) + j]; };
    for (qsizetype i = removed - 1; i >= 0; i--) {
        for (qsizetype j = added - 1; j >= 0; j--) {
            const float value = similar[i * added + j] = similarity(i, j);
            at(i, j) = std::max({value > 0 ? at(i + 1, j + 1) + value : 0, at(i + 1, j), at(i, j + 1)});
        }
    }
    for (qsizetype i = 0, j = 0; i < removed && j < added;) {
        const float value = similar[i * added + j];
        if (value > 0 && at(i, j) == at(i + 1, j + 1) + value) {
            markDifference(lines[first + i++], lines[first + removed + j++]);
        } else if (at(i + 1, j) >= at(i, j + 1)) {
            i++;
        } else {
            j++;
        }
    }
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

    for (qsizetype i = 0; i < lines.size();) {
        qsizetype removed = i;
        while (removed < lines.size() && lines[removed].kind == DiffLine::Removed) {
            removed++;
        }
        qsizetype added = removed;
        while (added < lines.size() && lines[added].kind == DiffLine::Added) {
            added++;
        }
        markBlock(lines, i, removed - i, added - removed);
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

// Such as "@@ -10,7 +10,8 @@ int main()" for the lines from first to end, with the function that they are in as git finds it
QString hunkText(const QList<DiffLine> &lines, qsizetype first, qsizetype end)
{
    const auto range = [&](int DiffLine::*number) {
        int start = 0, count = 0;
        for (qsizetype i = first; i < end; i++) {
            if (lines[i].*number > 0) {
                start = count++ == 0 ? lines[i].*number : start;
            }
        }
        return count == 1 ? QString::number(start) : u"%1,%2"_s.arg(start).arg(count);
    };
    QString function;
    for (qsizetype i = first - 1; i >= 0 && function.isEmpty(); i--) {
        const QString &text = lines[i].text;
        if (lines[i].kind == DiffLine::Hunk) {
            function = text.section("@@"_L1, 2).trimmed();
            break;
        } else if (lines[i].oldNumber > 0 && !text.isEmpty() && (text[0].isLetter() || text[0] == u'_' || text[0] == u'$')) {
            function = text.left(80).trimmed();
        }
    }
    return u"@@ -%1 +%2 @@"_s.arg(range(&DiffLine::oldNumber), range(&DiffLine::newNumber)) + (function.isEmpty() ? QString() : u' ' + function);
}

// Only the lines around the changes and those that are wanted too. The hunks then say how many are left out.
QList<DiffLine> closeLines(const QList<DiffLine> &lines, const QList<ShownLines> &more, bool isAll)
{
    const qsizetype size = lines.size();
    QList<bool> shown(size, false);
    for (qsizetype i = 0; i < size; i++) {
        const DiffLine &line = lines[i];
        if (line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            std::fill(shown.begin() + std::max<qsizetype>(0, i - linesAround), shown.begin() + std::min(size, i + linesAround + 1), true);
        } else if (line.kind == DiffLine::Info) {
            shown[i] = i == 0 || lines[i - 1].kind != DiffLine::Context || shown[i - 1] || line.text != noLineEnd;
        } else if (line.kind == DiffLine::Context) {
            shown[i] = shown[i] || std::any_of(more.cbegin(), more.cend(), [&](const ShownLines &some) {
                return line.oldNumber >= some.first && line.oldNumber <= some.last;
            });
        }
    }
    const auto endOf = [&](qsizetype i) { // Of the lines after each other that are all shown, or all left out
        const bool isShown = shown[i];
        while (i < size && shown[i] == isShown && lines[i].kind != DiffLine::Hunk) {
            i++;
        }
        return i;
    };
    for (bool isShown : {true, false}) {
        for (qsizetype i = 0, end = 0; i < size; i = std::max(end, i + 1)) {
            end = endOf(i);
            if (shown[i] != isShown || lines[i].kind == DiffLine::Hunk) {
                continue;
            } else if (isShown && std::all_of(lines.cbegin() + i, lines.cbegin() + end, [](const DiffLine &line) { return line.kind == DiffLine::Context; })) {
                std::fill(shown.begin() + i, shown.begin() + end, false); // The change that they were beside is gone
            } else if (!isShown && end - i < linesAround && i > 0 && lines[i - 1].kind != DiffLine::Hunk && end < size && lines[end].kind != DiffLine::Hunk) {
                std::fill(shown.begin() + i, shown.begin() + end, true); // A hunk takes a line too
            }
        }
    }

    QList<DiffLine> result;
    int lastNumber = 0; // Before the change
    bool isApart = false;
    for (qsizetype i = 0; i < size; i++) {
        const DiffLine &line = lines[i];
        if (line.kind == DiffLine::Hunk || !shown[i]) {
            isApart = true;
            continue;
        } else if (isApart && line.kind != DiffLine::Info) {
            DiffLine hunk;
            hunk.kind = DiffLine::Hunk;
            hunk.text = hunkText(lines, i, endOf(i));
            hunk.hidden = std::max(0, line.oldNumber - lastNumber - 1);
            result.append(hunk);
            isApart = false;
        }
        lastNumber = std::max(lastNumber, line.oldNumber);
        result.append(line);
    }
    const bool isCut = !lines.isEmpty() && lines.last().kind == DiffLine::Info && lines.last().text != noLineEnd; // It says that itself
    if (isApart && !isCut && !result.isEmpty() && lines.last().kind != DiffLine::Hunk && lastNumber > 0) {
        const auto last = std::find_if(lines.crbegin(), lines.crend(), [](const DiffLine &line) { return line.oldNumber > 0; });
        DiffLine end;
        end.kind = DiffLine::Hunk;
        end.text = u"…"_s;
        end.hidden = isAll ? last->oldNumber - lastNumber : -1;
        if (last->oldNumber > lastNumber) {
            result.append(end);
        }
    }
    return result;
}

void addFile(Diff &diff, const QString &path, QList<DiffLine> lines, bool withHeader)
{
    if (withHeader) {
        DiffLine header;
        header.kind = DiffLine::File;
        header.text = inOneLine(path);
        diff.lines.append(header);
    }
    setLanguage(lines, path);
    diff.lines += lines;
}

QStringList diffArguments(const QString &command)
{
    // With one line more than what is shown, to know if there are more
    return {command, u"-U%1"_s.arg(linesAround + 1), u"-p"_s, u"-M"_s, u"--no-color"_s, u"--no-ext-diff"_s, u"--no-textconv"_s, u"--submodule=short"_s,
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

QList<DiffLine> readFileChanges(const DiffRequest &request, const QString &around, const CancelFlag &cancel);

// The changes of a file with the lines around them that are wanted
QList<DiffLine> linesWithMore(const QList<DiffLine> &changes, const QString &path, const DiffRequest &request, const CancelFlag &cancel)
{
    QList<ShownLines> more = request.more;
    more.removeIf([&](const ShownLines &lines) { return lines.file != path; });
    if (!more.isEmpty()) {
        DiffRequest all = request;
        all.file = path;
        all.files.removeIf([&](const FileChange &file) { return file.path != path; });
        const QList<DiffLine> lines = readFileChanges(all, u"-U1000000"_s, cancel);
        if (!lines.isEmpty() && lines.size() < maxLinesWholeFile) { // Or changes at the end would be missing
            return closeLines(lines, more, true);
        }
    }
    return closeLines(changes, {}, false);
}

Diff readCommit(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff;
    QStringList args = diffArguments(u"show"_s) + QStringList{u"--diff-merges=first-parent"_s,
                       u"--date=format:%Y-%m-%d %H:%M"_s, request.file.isEmpty() ? u"--format=format:%h  %s%n%an, %ad%n%+b%x00"_s : u"--format=format:%h  %s%n%an, %ad%x00"_s,
                       u"--end-of-options"_s, request.commit, u"--"_s};
    if (!request.file.isEmpty()) {
        args.append(request.file);
        const QString before = nameBefore(request, cancel);
        if (!before.isEmpty()) {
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
        addFile(diff, name, linesWithMore(files[name], name, request, cancel), request.file.isEmpty());
    }
    return diff;
}

// What changed in the one file, with this many lines around each change
QList<DiffLine> readFileChanges(const DiffRequest &request, const QString &around, const CancelFlag &cancel)
{
    GitResult result;
    if (!request.commit.isEmpty()) {
        const QString before = nameBefore(request, cancel);
        result = runGit(request.path, diffArguments(u"show"_s) + QStringList{around, u"--diff-merges=first-parent"_s, u"--format="_s,
                        u"--end-of-options"_s, request.commit, u"--"_s, request.file} + (before.isEmpty() ? QStringList() : QStringList{before}),
                        cancel, maxBytes);
    } else if (!request.files.isEmpty() && request.files[0].status != '?' && request.files[0].status != 'D') {
        const FileChange &file = request.files[0];
        result = runGitOnFiles(request.path, diffArguments(u"diff"_s) + QStringList{around, request.against, u"--"_s, file.path}
                               + (file.oldPath.isEmpty() ? QStringList() : QStringList{file.oldPath}), cancel, maxBytes);
    }
    return result.ok && !result.truncated ? parseDiff(result.out, maxLinesWholeFile).value(request.file) : QList<DiffLine>();
}

// The whole file with the lines that were removed in it. Without lines when it did not change or is too large.
QList<DiffLine> readBothSides(const DiffRequest &request, const CancelFlag &cancel)
{
    QList<DiffLine> lines = readFileChanges(request, u"-U1000000"_s, cancel);
    lines.removeIf([](const DiffLine &line) { return line.kind == DiffLine::Hunk; }); // There is only one, with everything
    const bool hasText = std::any_of(lines.cbegin(), lines.cend(), [](const DiffLine &line) { return line.newNumber > 0; });
    return hasText ? lines : QList<DiffLine>();
}

void markChanges(QList<DiffLine> &lines, const QList<DiffLine> &changes)
{
    for (const DiffLine &change : changes) {
        if (change.kind == DiffLine::Added && change.newNumber <= lines.size()) {
            lines[change.newNumber - 1].changed = true;
        } else if (change.kind == DiffLine::Hunk && !lines.isEmpty()) {
            // @@ -10,2 +9,0 @@ is when two lines after line 9 were removed. At the end of the file the last one has the mark.
            const QStringList now = change.text.section(u' ', 2, 2).mid(1).split(u',');
            if (now.value(1) == "0"_L1) {
                lines[std::clamp<qsizetype>(now[0].toInt(), 0, lines.size() - 1)].removedAbove = true;
            }
        }
    }
}

GitResult fileIn(const QString &commit, const QString &file, const DiffRequest &request, qint64 most, const CancelFlag &cancel)
{
    return runGit(request.path, {u"show"_s, u"--no-textconv"_s, u"--end-of-options"_s, commit + u':' + file}, cancel, most);
}

// As it is now. Nothing when it is gone, larger than that or not a normal file.
std::optional<QByteArray> fileNow(const DiffRequest &request, qint64 most)
{
    QFile file(request.path + u'/' + request.file);
    const QFileInfo info(file);
    return info.isFile() && !info.isSymLink() && info.size() <= most && file.open(QIODevice::ReadOnly) ? std::optional(file.readAll()) : std::nullopt;
}

Diff readWholeFile(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff;
    QList<DiffLine> lines = request.sides == Sides::One ? QList<DiffLine>() : readBothSides(request, cancel);
    if (lines.isEmpty()) {
        if (request.commit.isEmpty()) {
            lines = readFile(request.path + u'/' + request.file, DiffLine::Context, maxLinesWholeFile);
        } else {
            const GitResult result = fileIn(request.commit, request.file, request, maxBytes, cancel);
            if (!result.ok) {
                diff.error = result.error;
                return diff;
            }
            lines = linesOf(result.out, DiffLine::Context, maxLinesWholeFile, result.truncated, result.out.size());
        }
        markChanges(lines, readFileChanges(request, u"-U0"_s, cancel));
    }
    addFile(diff, request.file, lines, false);
    return diff;
}

void readDrawing(Picture &picture, const QByteArray &data)
{
    picture.isDrawing = true;
    picture.format = u"SVG"_s;
    QSvgRenderer renderer(isAlone(data) ? data : QByteArray());
    picture.size = renderer.defaultSize();
    if (renderer.isValid() && !picture.size.isEmpty()) {
        renderer.setAspectRatioMode(Qt::KeepAspectRatio);
        picture.image = QImage(picture.size.scaled(drawingSide, drawingSide, Qt::KeepAspectRatio).expandedTo({1, 1}), QImage::Format_ARGB32_Premultiplied);
        picture.image.fill(Qt::transparent);
        QPainter painter(&picture.image);
        renderer.render(&painter);
    }
}

Picture readPicture(const QByteArray &data, const QString &path)
{
    Picture picture;
    picture.isThere = true;
    picture.bytes = data.size();
    if (isPdf(path)) {
        picture.format = u"PDF"_s;
        picture.pdf = data.left(1024).contains("%PDF-") ? data : QByteArray(); // With Git LFS it can be something else
        return picture;
    }
    if (isDrawing(path)) {
        readDrawing(picture, data);
        return picture;
    }
    QBuffer buffer;
    buffer.setData(data);
    QImageReader reader(&buffer); // It sees from the data what it is, as the name can be wrong
    reader.setAutoTransform(true);
    picture.format = QString::fromLatin1(reader.format()).toUpper();
    picture.size = reader.size();
    if (std::max(picture.size.width(), picture.size.height()) > maxPictureSide) {
        reader.setScaledSize(picture.size.scaled(maxPictureSide, maxPictureSide, Qt::KeepAspectRatio));
    }
    if (reader.transformation() & QImageIOHandler::TransformationRotate90) {
        picture.size.transpose();
    }
    picture.image = reader.read();
    if (picture.size.isEmpty()) { // Not all formats say it before
        picture.size = picture.image.size();
    }
    return picture;
}

void readPictures(Diff &diff, const DiffRequest &request, const CancelFlag &cancel)
{
    const auto fromGit = [&](const QString &commit, const QString &path) {
        const GitResult result = fileIn(commit, path, request, maxPictureBytes, cancel);
        return result.ok && !result.truncated ? readPicture(result.out, path) : Picture();
    };
    if (!request.commit.isEmpty()) {
        const QString before = nameBefore(request, cancel);
        diff.pictureBefore = fromGit(request.commit + u"^1"_s, before.isEmpty() ? request.file : before);
        diff.pictureNow = fromGit(request.commit, request.file);
        diff.isPictureChanged = true;
    } else {
        const FileChange change = request.files.value(0);
        diff.isPictureChanged = !request.files.isEmpty();
        if (diff.isPictureChanged && change.status != '?' && !request.against.isEmpty()) {
            diff.pictureBefore = fromGit(request.against, change.oldPath.isEmpty() ? request.file : change.oldPath);
        }
        if (const auto now = fileNow(request, maxPictureBytes)) {
            diff.pictureNow = readPicture(*now, request.file);
        }
    }
    const auto canShow = [](const Picture &picture) { return !picture.image.isNull() || !picture.pdf.isEmpty(); };
    if (!canShow(diff.pictureBefore) && !canShow(diff.pictureNow)) { // The lines say what it is
        diff.pictureBefore = diff.pictureNow = {};
    }
}

// Empty when the file is gone or can not be read. The lines beside it say why.
QString readPage(const DiffRequest &request, const CancelFlag &cancel)
{
    QByteArray text;
    if (request.commit.isEmpty()) {
        text = fileNow(request, maxPageBytes).value_or(QByteArray());
    } else {
        const GitResult result = fileIn(request.commit, request.file, request, maxPageBytes, cancel);
        text = result.ok && !result.truncated ? result.out : QByteArray();
    }
    return QString::fromUtf8(text.replace("\r\n", "\n"));
}

Diff readChanges(const DiffRequest &request, const CancelFlag &cancel);

// Puts what was there before in a text of its own
void splitSides(Diff &diff)
{
    const auto has = [&](int DiffLine::*number) {
        return std::any_of(diff.lines.cbegin(), diff.lines.cend(), [number](const DiffLine &line) { return line.*number > 0; });
    };
    if (!has(&DiffLine::oldNumber) || !has(&DiffLine::newNumber)) {
        return;
    }
    QList<DiffLine> before, now;
    DiffBlock block{0, 0, 0, 0};
    const auto endBlock = [&]() {
        block.beforeCount = int(before.size()) - block.before;
        block.nowCount = int(now.size()) - block.now;
        if (block.beforeCount > 0 || block.nowCount > 0) {
            diff.blocks.append(block);
        }
    };
    DiffLine::Kind last = DiffLine::Context;
    for (const DiffLine &line : std::as_const(diff.lines)) {
        // A line about the end of the file belongs to the one before it
        const DiffLine::Kind kind = line.kind == DiffLine::Info ? last : line.kind;
        if (kind == DiffLine::Removed) {
            before.append(line);
        } else if (kind == DiffLine::Added) {
            now.append(line);
        } else {
            endBlock();
            before.append(line);
            now.append(line);
            if (line.kind == DiffLine::Info) {
                before.last().text.clear();
            }
            block = {int(before.size()), 0, int(now.size()), 0};
        }
        last = kind;
    }
    endBlock();
    diff.before = before;
    diff.lines = now;
}

// Blank lines make both sides of each block as long
void alignSides(Diff &diff)
{
    DiffLine blank;
    blank.kind = DiffLine::Blank;
    QList<DiffLine> before, now;
    const auto addUntil = [&](int beforeEnd, int nowEnd, int &beforeNext, int &nowNext) {
        before += diff.before.mid(beforeNext, beforeEnd - beforeNext);
        now += diff.lines.mid(nowNext, nowEnd - nowNext);
        const qsizetype size = std::max(before.size(), now.size());
        before.resize(size, blank);
        now.resize(size, blank);
        beforeNext = beforeEnd;
        nowNext = nowEnd;
    };
    int beforeNext = 0, nowNext = 0;
    for (const DiffBlock &block : std::as_const(diff.blocks)) {
        addUntil(block.before, block.now, beforeNext, nowNext);
        addUntil(block.before + block.beforeCount, block.now + block.nowCount, beforeNext, nowNext);
    }
    addUntil(int(diff.before.size()), int(diff.lines.size()), beforeNext, nowNext);
    diff.before = before;
    diff.lines = now;
    diff.blocks.clear();
}

// Lines that were put in after the sides were split, only in the text that is there now
void addNoteBlock(QList<DiffBlock> &blocks, int first, int count)
{
    DiffBlock note{first, 0, first, count, true};
    qsizetype index = blocks.size();
    for (qsizetype i = blocks.size() - 1; i >= 0 && blocks[i].now + blocks[i].nowCount > first; i--) {
        if (blocks[i].now < first) { // In it
            blocks[i].nowCount += count;
            return;
        }
        blocks[i].now += count;
        index = i;
    }
    if (index > 0) {
        const DiffBlock &last = blocks[index - 1];
        note.before = first - last.now - last.nowCount + last.before + last.beforeCount;
    }
    blocks.insert(index, note);
}

void addNote(Diff &diff, const DiffRequest &request)
{
    int first = -1;
    if (request.firstLine > 0) {
        const auto isMeant = [&request](const DiffLine &line) {
            return line.newNumber >= request.firstLine && line.newNumber <= std::max(request.firstLine, request.lastLine);
        };
        for (qsizetype i = 0; i < diff.lines.size(); i++) {
            if (isMeant(diff.lines[i])) {
                diff.lines[i].marked = true;
                first = first < 0 ? int(i) : first;
            }
        }
        for (DiffLine &line : diff.before) {
            line.marked = isMeant(line);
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
        if (!diff.before.isEmpty()) {
            addNoteBlock(diff.blocks, std::max(first, 0), int(notes.size()));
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
                line = infoLine(noLineEnd);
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
            lines.append(infoLine((row.startsWith('r') ? u"Renamed from %1"_s : u"Copied from %1"_s).arg(inOneLine(oldName))));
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

QString inOneLine(const QString &path)
{
    static const QRegularExpression breaks(u"[\\n\\r\\x{2028}\\x{2029}]"_s);
    return QString(path).replace(breaks, u"␤"_s);
}

bool isPicture(const QString &path)
{
    static const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    const QByteArray ending = QFileInfo(path).suffix().toLower().toLatin1();
    return isDrawing(path) || isPdf(path) || formats.contains(ending);
}

bool isPdf(const QString &path)
{
    return path.endsWith(".pdf"_L1, Qt::CaseInsensitive);
}

bool isDrawing(const QString &path)
{
    return path.endsWith(".svg"_L1, Qt::CaseInsensitive);
}

Diff readDiff(const DiffRequest &request, const CancelFlag &cancel)
{
    Diff diff = request.wholeFile ? readWholeFile(request, cancel)
              : !request.commit.isEmpty() ? readCommit(request, cancel) : readChanges(request, cancel);
    if (diff.error.isEmpty() && request.withPictures && !diff.lines.isEmpty() && isPicture(request.file)) {
        readPictures(diff, request, cancel);
        if (diff.pictureBefore.isThere || diff.pictureNow.isThere) {
            return diff;
        }
    }
    if (diff.error.isEmpty()) {
        if (request.sides != Sides::One) {
            splitSides(diff);
        }
        if (request.withPage && !diff.lines.isEmpty()) {
            diff.page = readPage(request, cancel);
        }
        addNote(diff, request);
        if (request.sides == Sides::Aligned && !diff.before.isEmpty()) {
            alignSides(diff);
        }
        const auto isCode = [](const DiffLine &line) { return line.kind <= DiffLine::Removed; };
        const auto isOther = [&isCode](const DiffLine &line) { return isCode(line) && line.language != Language::Markdown; };
        const qsizetype length = std::accumulate(diff.lines.cbegin(), diff.lines.cend(), qsizetype(0), [](qsizetype sum, const DiffLine &line) {
            return sum + line.text.size() + 1;
        });
        diff.wrap = length <= maxWrapped && std::any_of(diff.lines.cbegin(), diff.lines.cend(), isCode) && std::none_of(diff.lines.cbegin(), diff.lines.cend(), isOther);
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
            lines = linesWithMore(parsed.take(file.path), file.path, request, cancel);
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

Diff diffOf(const QString &before, const QString &now, const QString &name, int firstLine)
{
    constexpr int most = 3000;
    const auto linesIn = [](QString text) {
        if (text.endsWith(u'\n')) {
            text.chop(1);
        }
        return text.isEmpty() ? QStringList() : text.split(u'\n');
    };
    const QStringList oldLines = linesIn(before), newLines = linesIn(now);
    const QList<int> same = oldLines.isEmpty() || newLines.isEmpty() ? QList<int>(newLines.size(), -1)
                            : sameLines(oldLines.join(u'\n') + u'\n', newLines.join(u'\n') + u'\n');
    QList<DiffLine> all;
    const auto add = [&](DiffLine::Kind kind, const QString &text, int oldLine, int newLine) {
        DiffLine line;
        line.kind = kind;
        line.text = cleanText(text.toUtf8());
        if (firstLine > 0) {
            line.oldNumber = kind == DiffLine::Added ? 0 : firstLine + oldLine;
            line.newNumber = kind == DiffLine::Removed ? 0 : firstLine + newLine;
        }
        all.append(line);
    };
    int old = 0;
    qsizetype next = -1; // The next line that was there before
    for (int i = 0; i <= newLines.size(); i++) {
        if (i < newLines.size() && same[i] < 0) {
            if (next < i) {
                next = std::find_if(same.cbegin() + i, same.cbegin() + newLines.size(), [](int line) { return line >= 0; }) - same.cbegin();
            }
            for (const int end = next < newLines.size() ? same[next] : int(oldLines.size()); old < end; old++) { // Before what replaces them
                add(DiffLine::Removed, oldLines[old], old, 0);
            }
            add(DiffLine::Added, newLines[i], 0, i);
            continue;
        }
        for (const int end = i < newLines.size() ? same[i] : int(oldLines.size()); old < end; old++) {
            add(DiffLine::Removed, oldLines[old], old, 0);
        }
        if (i < newLines.size()) {
            add(DiffLine::Context, newLines[i], old++, i);
        }
    }

    // Only what is near a change
    Diff diff;
    QList<bool> isNear(all.size(), false);
    for (qsizetype i = 0; i < all.size(); i++) {
        if (all[i].kind != DiffLine::Context) {
            (all[i].kind == DiffLine::Added ? diff.added : diff.removed)++;
            std::fill(isNear.begin() + qMax(0, i - linesAround), isNear.begin() + qMin(all.size(), i + linesAround + 1), true);
        }
    }
    const qsizetype lastNear = isNear.lastIndexOf(true);
    for (qsizetype i = 0; i < all.size(); i++) {
        if (diff.lines.size() >= most) {
            diff.lines.append(infoLine(u"The rest is not shown, as it is very long"_s));
            break;
        } else if (isNear[i]) {
            diff.lines.append(all[i]);
        } else if (i > 0 && isNear[i - 1] && i < lastNear) {
            DiffLine hunk;
            hunk.kind = DiffLine::Hunk;
            hunk.text = u"…"_s;
            diff.lines.append(hunk);
        }
    }
    finishFile(diff.lines);
    setLanguage(diff.lines, name);
    return diff;
}
