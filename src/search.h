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

#ifndef SEARCH_H
#define SEARCH_H

#include "git.h"
#include <QList>

// How well a word fits to a text. The letters have to be there in their order, but there can be others between them.
struct FuzzyMatch {
    int score = -1; // Higher is better, -1 when it does not fit
    QList<int> positions = {}; // Of the letters in the text
};
// With a mistake allowed one letter of the word can be wrong, too many or in the wrong place
FuzzyMatch fuzzyMatch(const QString &text, const QString &word, bool allowMistake = false);

struct SearchHit {
    enum Kind { Repository, File, Commit, Line };
    Kind kind = Line;
    QString file = {};
    int line = 0;
    QString commit = {};
    QString text = {}; // The line, the subject of the commit or the name
    QString function = {}; // That the line is in, as git finds it
    int score = 0;
    QList<int> positions = {}; // What to point out in the text
    qint64 time = 0; // When the file changed, 0 when it has no changes, or when the commit was made
};

// The words of a search. Those with a slash and those that start with a dot are parts of the path.
struct SearchQuery {
    QStringList words;
    QStringList paths;
    int line = 0; // From :120 at the end
    bool isEmpty() const { return words.isEmpty() && paths.isEmpty(); }
    bool fitsPath(const QString &file) const;
};
SearchQuery parseQuery(const QString &text);

// All of the words have to be there. The score of what does not fit is -1.
constexpr int changedScore = 15; // More for files that have changes
SearchHit matchFile(const SearchQuery &query, const QString &file, qint64 changed, bool allowMistake = false);

struct CommitInfo {
    QString hash, subject;
    qint64 time;
};
QList<CommitInfo> listSubjects(const QString &path, const CancelFlag &cancel = {}); // Of the commits. The most recent ones first
SearchHit matchCommit(const SearchQuery &query, const CommitInfo &commit);

// Lines in all files that git does not ignore, with the best ones first. Waits for git.
QList<SearchHit> searchLines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel);

#endif // SEARCH_H
