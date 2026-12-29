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
constexpr qint64 maxBytes = 32 << 20;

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

QList<DiffLine> readUntracked(const QString &path, int maxLines)
{
    QList<DiffLine> lines;
    QFileInfo info(path);
    QByteArray data;
    bool cut = false;
    if (info.isSymLink()) {
        data = info.readSymLink().toUtf8();
        lines.append(infoLine(u"Symbolic link"_s));
    } else {
        QFile file(path);
        if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
            return {infoLine(u"The file can not be read"_s)};
        }
        data = file.read(maxBytes);
        cut = !file.atEnd();
    }

    if (data.left(8000).contains('\0')) {
        return {infoLine(u"Binary file, %1"_s.arg(QLocale().formattedDataSize(info.size())))};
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
        line.kind = DiffLine::Added;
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
    Diff diff;
    QList<FileChange> files = request.files;
    if (request.withHeaders) {
        std::sort(files.begin(), files.end(), [](const FileChange &a, const FileChange &b) { return a.path < b.path; });
    }

    // Leave out what is too large before git makes it
    int maxLines = request.withHeaders ? maxLinesFileInAll : maxLinesFile;
    int total = 0;
    QSet<QString> leftOut;
    QStringList names;
    for (const FileChange &file : std::as_const(files)) {
        int count = std::max(file.added, 0) + std::max(file.removed, 0);
        if (request.withHeaders && (count > maxLines || total + count > maxLinesAll)) {
            leftOut.insert(file.path);
            continue;
        }
        total += count;
        if (file.status != '?') {
            names.append(file.path);
            if (!file.oldPath.isEmpty()) {
                names.append(file.oldPath);
            }
        }
    }

    QHash<QString, QList<DiffLine>> parsed;
    if (!names.isEmpty()) {
        GitResult result = runGit(request.path, QStringList{u"diff"_s, u"-p"_s, u"-M"_s, u"--no-color"_s,
                                  u"--no-ext-diff"_s, u"--no-textconv"_s, u"--submodule=short"_s, u"--src-prefix=a/"_s,
                                  u"--dst-prefix=b/"_s, request.against, u"--"_s} + names, cancel, maxBytes);
        if (!result.ok) {
            diff.error = result.error;
            return diff;
        }
        // The headers of the hunks count too
        parsed = parseDiff(result.out, request.withHeaders ? 2 * maxLines : maxLines);
        result = GitResult();
    }

    for (const FileChange &file : std::as_const(files)) {
        if (cancel && *cancel) {
            break;
        }
        if (request.withHeaders) {
            DiffLine header;
            header.kind = DiffLine::File;
            header.text = file.path;
            diff.lines.append(header);
        }
        if (leftOut.contains(file.path)) {
            diff.lines.append(infoLine(u"%1 changed lines. Select the file to see them."_s
                                       .arg(QLocale().toString(std::max(file.added, 0) + std::max(file.removed, 0)))));
        } else if (file.status == '?') {
            diff.lines += readUntracked(request.path + u'/' + file.path, maxLines);
        } else {
            QList<DiffLine> lines = parsed.take(file.path);
            if (lines.isEmpty() && file.status == 'A') {
                lines.append(infoLine(u"Empty file"_s));
            }
            diff.lines += lines;
        }
    }
    return diff;
}
