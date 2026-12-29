#ifndef DIFF_H
#define DIFF_H

#include "git.h"
#include "highlight.h"

struct DiffLine {
    enum Kind : quint8 { Context, Added, Removed, Hunk, File, Info, Note };

    QString text; // Without the sign in front
    int oldNumber = 0; // 0 when there is none
    int newNumber = 0;
    int markStart = 0; // The part that is different from the line that it replaces
    int markLength = 0;
    Kind kind = Context;
    Language language = Language::None;
    quint8 state = 0; // For the highlighting, see highlightLine
    bool marked = false; // It is in the range that is pointed out
    bool changed = false; // When a whole file is shown: this line is new or changed
};

struct Diff {
    QList<DiffLine> lines;
    QString error;
};

struct DiffRequest {
    QString path; // Of the repository
    QString against; // The commit to compare with
    QList<FileChange> files;
    bool withHeaders = false; // A line with the name before each file. The files are then in the order of their names.

    QString file; // Only this one, needed for the next two
    bool wholeFile = false; // The file as it is and not its changes
    QString commit; // The changes or the file in this commit, and not those that are there now

    int firstLine = 0; // The range to point out, with the numbers of the new file
    int lastLine = 0;
    QString note; // Shown above the range
};

// Reads what is asked for. Waits for git.
Diff readDiff(const DiffRequest &request, const CancelFlag &cancel = {});

// Lines from the output of git diff, by the name of the file
QHash<QString, QList<DiffLine>> parseDiff(const QByteArray &data, int maxLines);

#endif // DIFF_H
