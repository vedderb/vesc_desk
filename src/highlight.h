#ifndef HIGHLIGHT_H
#define HIGHLIGHT_H

#include <QColor>
#include <QList>
#include <QString>

// Syntax highlighting of one line at a time. Only a small state is needed from the line before, so that just the lines
// that can be seen have to be highlighted.

enum class Language : quint8 { None, Cpp, JavaScript, Python, Shell, Config, Json, Lisp, Markdown, Xml };

enum class Style : quint8 { Comment, String, Number, Keyword, Type, Function, Preprocessor, Key, Heading };

struct StyledPart {
    int start;
    int length;
    Style style;
};

Language languageOf(const QString &path);

// Returns the state for the next line. The first line has state 0.
quint8 highlightLine(Language language, QStringView line, quint8 state, QList<StyledPart> *parts = nullptr);

// The state of the first line of some lines from the middle of a file, as far as that can be seen from them
quint8 guessState(Language language, const QList<QStringView> &lines);

QColor styleColor(Style style, bool dark);

#endif // HIGHLIGHT_H
