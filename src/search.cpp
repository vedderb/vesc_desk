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

#include "search.h"
#include <QRegularExpression>
#include <QVarLengthArray>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

// Of each letter that fits
constexpr int letterScore = 16;
constexpr int nextToScore = 12; // Right after the one before
constexpr int startScore = 10; // At the start of a word or of a part of a name such as heatRate or heat_rate
constexpr int sameCaseScore = 1;
constexpr int gapCost = 4;
constexpr int gapLetterCost = 1;
// Of the whole word
constexpr int wholeWordScore = 25;
constexpr int mistakeCost = 60;
// Of a hit
constexpr int nameScore = 40; // In the name of a file and not in its folders
constexpr int definitionScore = 60;

constexpr int maxLineLength = 400; // Longer ones are mostly not written by hand
constexpr int maxCommits = 5000;
constexpr int maxHits = 300;
constexpr int enoughHits = 30;
constexpr qint64 maxBytes = 8 << 20;

bool isStart(const QString &text, qsizetype pos)
{
    if (pos == 0) {
        return true;
    }
    const QChar before = text[pos - 1], here = text[pos];
    return (!before.isLetterOrNumber() && here.isLetterOrNumber()) || (before.isLower() && here.isUpper())
           || (before.isLetter() && here.isDigit());
}

bool isEnd(const QString &text, qsizetype pos)
{
    return pos >= text.size() || !(text[pos].isLetterOrNumber() || text[pos] == u'_');
}

// Finds the best places for the letters. best[i][j] is the score with letter i of the word at position j of the text.
FuzzyMatch matchLetters(const QString &text, const QString &word)
{
    FuzzyMatch match;
    const qsizetype n = text.size(), m = word.size();
    if (m == 0 || m > n || m > 64) {
        return match;
    }
    const QString lowText = text.toLower(), lowWord = word.toLower();
    if (lowText.size() != n || lowWord.size() != m) {
        return match; // A letter that has another length in lower case
    }
    qsizetype found = 0; // Most texts do not fit at all
    for (qsizetype j = 0; j < n && found < m; j++) {
        found += lowText[j] == lowWord[found];
    }
    if (found < m) {
        return match;
    }

    constexpr int none = -100000;
    QVarLengthArray<int, 4096> best(n * m), from(n * m);
    for (qsizetype i = 0; i < m; i++) {
        int gapBest = none; // Of the letter before, when it is not right before this one
        int gapFrom = -1;
        for (qsizetype j = 0; j < n; j++) {
            if (gapBest != none) {
                gapBest -= gapLetterCost;
            }
            if (i > 0 && j >= 2 && best[(i - 1) * n + j - 2] != none && best[(i - 1) * n + j - 2] - gapCost > gapBest) {
                gapBest = best[(i - 1) * n + j - 2] - gapCost;
                gapFrom = int(j - 2);
            }
            int &score = best[i * n + j];
            score = none;
            from[i * n + j] = -1;
            if (lowText[j] != lowWord[i]) {
                continue;
            }
            const int own = letterScore + (isStart(text, j) ? startScore : 0) + (text[j] == word[i] ? sameCaseScore : 0);
            if (i == 0) {
                score = own;
                continue;
            }
            const int before = j > 0 ? best[(i - 1) * n + j - 1] : none;
            if (before != none && before + nextToScore >= gapBest) {
                score = before + nextToScore + own;
                from[i * n + j] = int(j - 1);
            } else if (gapBest != none) {
                score = gapBest + own;
                from[i * n + j] = gapFrom;
            }
        }
    }
    const auto *last = best.constData() + (m - 1) * n;
    qsizetype end = std::max_element(last, last + n) - last;
    match.score = last[end];
    for (qsizetype i = m - 1; i >= 0; i--) {
        match.positions.prepend(int(end));
        end = from[i * n + end];
    }
    const int first = match.positions.first(), after = match.positions.last() + 1;
    if (after - first == m && isStart(text, first) && isEnd(text, after)) {
        match.score += wholeWordScore;
    }
    // Letters that are spread over the text are not what was meant
    if (match.score < letterScore * m) {
        return FuzzyMatch();
    }
    return match;
}

// Without one of its letters. That also finds two that were swapped and one that is wrong.
QStringList withoutOneLetter(const QString &word)
{
    QStringList list;
    if (word.size() >= 4) {
        for (qsizetype i = 0; i < word.size(); i++) {
            list.append(QString(word).remove(i, 1));
        }
        list.removeDuplicates();
    }
    return list;
}

// Adds the match of each word, or returns false when one of them does not fit
bool matchWords(const QStringList &words, const QString &text, bool allowMistake, SearchHit &hit)
{
    for (const QString &word : words) {
        const FuzzyMatch match = fuzzyMatch(text, word, allowMistake);
        if (match.score < 0) {
            return false;
        }
        hit.score += match.score;
        hit.positions += match.positions;
    }
    return true;
}

bool isDefinition(const QString &line, const QList<int> &positions)
{
    if (positions.isEmpty() || line.endsWith(u';')) {
        return false;
    }
    static const QRegularExpression keyword(u"\\b(class|struct|enum|union|namespace|def|defun|defunret|define|fn|func|function|"
                                            "interface|trait|type|typedef|using|property|signal)\\s+[\\w:&*<>]*$"_s);
    qsizetype start = positions.first();
    while (start > 0 && (line[start - 1].isLetterOrNumber() || line[start - 1] == u'_')) {
        start--;
    }
    if (QStringView(line).left(start).contains(keyword)) {
        return true;
    }
    // A function: the name comes right before a parenthesis, and the line starts at the left with its type
    qsizetype end = positions.last() + 1;
    while (end < line.size() && (line[end].isLetterOrNumber() || line[end] == u'_')) {
        end++;
    }
    return end < line.size() && line[end] == u'(' && start > 0 && !line[0].isSpace() && line[0].isLetter()
           && !line.left(start).contains(u'(') && !line.left(start).contains(u'=');
}

QString escaped(QChar letter)
{
    return u"\\.[]{}()*+?^$|"_s.contains(letter) ? u"\\"_s + letter : QString(letter);
}

// For git grep: the letters with up to two others between them
QString pattern(const QString &word)
{
    QString text;
    for (const QChar letter : word) {
        text += (text.isEmpty() ? QString() : u"[[:alnum:]_]{0,2}"_s) + escaped(letter);
    }
    return text;
}

} // namespace

FuzzyMatch fuzzyMatch(const QString &text, const QString &word, bool allowMistake)
{
    FuzzyMatch best = matchLetters(text, word);
    if (best.score < 0 && allowMistake) {
        const QStringList others = withoutOneLetter(word);
        for (const QString &other : others) {
            FuzzyMatch match = matchLetters(text, other);
            match.score -= match.score < 0 ? 0 : mistakeCost;
            if (match.score > best.score) {
                best = match;
            }
        }
    }
    return best;
}

SearchQuery parseQuery(const QString &text)
{
    SearchQuery query;
    static const QRegularExpression lineEnd(u":(\\d*)$"_s);
    const QRegularExpressionMatch line = lineEnd.match(text);
    query.line = line.captured(1).toInt();
    const QStringList words = (line.hasMatch() ? text.left(line.capturedStart()) : text).split(u' ', Qt::SkipEmptyParts);
    for (const QString &word : words) {
        (word.contains(u'/') || (word.startsWith(u'.') && word.size() > 1) ? query.paths : query.words).append(word);
    }
    return query;
}

bool SearchQuery::fitsPath(const QString &file) const
{
    return std::all_of(paths.cbegin(), paths.cend(), [&](const QString &part) {
        return part.startsWith(u'.') ? file.endsWith(part, Qt::CaseInsensitive) : file.contains(part, Qt::CaseInsensitive);
    });
}

SearchHit matchFile(const SearchQuery &query, const QString &file, qint64 changed, bool allowMistake)
{
    SearchHit hit{SearchHit::File, file};
    hit.text = file;
    hit.time = changed;
    hit.score = -1;
    if (!query.fitsPath(file)) {
        return hit;
    }
    hit.score = 0;
    const int name = int(file.lastIndexOf(u'/')) + 1;
    for (const QString &word : query.words) {
        FuzzyMatch match = fuzzyMatch(file.mid(name), word, allowMistake);
        if (match.score >= 0) {
            match.score += nameScore;
            for (int &position : match.positions) {
                position += name;
            }
        } else {
            match = fuzzyMatch(file, word, allowMistake);
        }
        if (match.score < 0) {
            hit.score = -1;
            return hit;
        }
        hit.score += match.score;
        hit.positions += match.positions;
    }
    hit.score = std::max(0, hit.score + (changed > 0 ? changedScore : 0) - int(file.size()) / 10);
    return hit;
}

QList<CommitInfo> listSubjects(const QString &path, const CancelFlag &cancel)
{
    const GitResult result = runGit(path, {u"log"_s, u"-n%1"_s.arg(maxCommits), u"--format=%h%x00%ct%x00%s"_s}, cancel);
    QList<CommitInfo> commits;
    const QStringList lines = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QStringList parts = line.split(QChar(0));
        if (parts.size() == 3) {
            commits.append({parts[0], parts[2], parts[1].toLongLong() * 1000});
        }
    }
    return commits;
}

SearchHit matchCommit(const SearchQuery &query, const CommitInfo &commit)
{
    SearchHit hit{SearchHit::Commit};
    hit.commit = commit.hash;
    hit.text = commit.subject;
    hit.time = commit.time;
    const bool isHash = query.words.size() == 1 && query.words[0].size() >= 6
                        && (commit.hash.startsWith(query.words[0], Qt::CaseInsensitive)
                            || query.words[0].startsWith(commit.hash, Qt::CaseInsensitive));
    if (isHash) {
        hit.score = 1000;
    } else if (query.words.isEmpty() || !query.paths.isEmpty() || !matchWords(query.words, commit.subject, false, hit)) {
        hit.score = -1;
    } else {
        hit.score = std::max(0, hit.score - int(commit.subject.size()) / 20);
    }
    return hit;
}

QList<SearchHit> searchLines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel)
{
    QList<SearchHit> hits;
    if (query.words.isEmpty() || std::all_of(query.words.cbegin(), query.words.cend(), [](const QString &word) {
            return word.size() < 2;
        })) {
        return hits; // That would be nearly every line
    }

    // git finds the lines, and their order is made here
    auto search = [&](const QStringList &patterns, bool fuzzy) {
        hits.clear();
        QStringList arguments{u"grep"_s, u"--no-color"_s, u"--no-column"_s, u"-z"_s, u"-n"_s, u"-p"_s, u"-I"_s, u"-i"_s, u"--untracked"_s,
                              fuzzy ? u"-E"_s : u"-F"_s};
        for (const QString &one : patterns) {
            arguments += arguments.last() == (fuzzy ? "-E"_L1 : "-F"_L1) ? QStringList() : QStringList(u"--and"_s);
            arguments += {u"-e"_s, one};
        }
        const GitResult result = runGit(path, arguments, cancel, maxBytes);
        QString file, function;
        // Each line is the file, the number and the text
        for (qsizetype pos = 0; pos < result.out.size() && !(cancel && *cancel);) {
            const qsizetype nameEnd = result.out.indexOf('\0', pos);
            const qsizetype numberEnd = nameEnd < 0 ? -1 : result.out.indexOf('\0', nameEnd + 1);
            if (numberEnd < 0) {
                break;
            }
            qsizetype end = result.out.indexOf('\n', numberEnd + 1);
            end = end < 0 ? result.out.size() : end;
            const QString name = QString::fromUtf8(result.out.mid(pos, nameEnd - pos));
            const int number = result.out.mid(nameEnd + 1, numberEnd - nameEnd - 1).toInt();
            const QString full = QString::fromUtf8(result.out.mid(numberEnd + 1, std::min<qsizetype>(end - numberEnd - 1,
                                                                                                     maxLineLength)));
            pos = end + 1;
            if (name != file) {
                file = name;
                function.clear();
            }
            const bool isFunction = !full.isEmpty() && (full[0].isLetter() || full[0] == u'_' || full[0] == u'(');
            SearchHit hit{SearchHit::Line, file, number};
            if (query.fitsPath(file) && matchWords(query.words, full, allowMistake, hit)) {
                hit.score += isDefinition(full, hit.positions) ? definitionScore : 0;
                qsizetype start = 0;
                while (start < full.size() && full[start].isSpace()) {
                    start++;
                }
                hit.text = full.mid(start).trimmed();
                for (int &position : hit.positions) {
                    position -= int(start);
                }
                hit.function = isFunction ? QString() : function;
                hit.score = std::max(0, hit.score - int(hit.text.size()) / 10);
                hits.append(hit);
            }
            if (isFunction) { // Also those that git only shows as the next lines are in them
                function = full.trimmed();
            }
        }
    };
    search(query.words, false);
    if (hits.size() < enoughHits) {
        QStringList patterns;
        for (const QString &word : query.words) {
            QStringList choices{pattern(word)};
            const QStringList others = allowMistake ? withoutOneLetter(word) : QStringList();
            for (const QString &other : others) {
                choices.append(pattern(other));
            }
            patterns.append(choices.join(u'|'));
        }
        search(patterns, true);
    }

    const qsizetype count = std::min<qsizetype>(hits.size(), maxHits);
    std::partial_sort(hits.begin(), hits.begin() + count, hits.end(), [](const SearchHit &a, const SearchHit &b) {
        return a.score != b.score ? a.score > b.score : a.file != b.file ? a.file < b.file : a.line < b.line;
    });
    hits.resize(count);
    return hits;
}
