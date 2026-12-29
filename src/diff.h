#ifndef DIFF_H
#define DIFF_H

#include "git.h"

struct DiffLine {
    enum Kind : quint8 { Context, Added, Removed, Hunk, File, Info };

    QString text; // Without the sign in front
    int oldNumber = 0; // 0 when there is none
    int newNumber = 0;
    int markStart = 0; // The part that is different from the line that it replaces
    int markLength = 0;
    Kind kind = Context;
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
};

// Reads the changes of the files. Waits for git.
Diff readDiff(const DiffRequest &request, const CancelFlag &cancel = {});

// Lines from the output of git diff, by the name of the file
QHash<QString, QList<DiffLine>> parseDiff(const QByteArray &data, int maxLines);

#endif // DIFF_H
