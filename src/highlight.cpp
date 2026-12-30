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

#include "highlight.h"
#include "theme.h"
#include <QHash>
#include <QSet>

using namespace Qt::StringLiterals;

namespace {

enum State : quint8 { Normal, InComment, InSingleQuotes, InDoubleQuotes, InBackticks, InString, InCode, InTag };

using Words = QSet<QStringView>;

Words words(const char16_t *text)
{
    Words set;
    const auto parts = QStringView(text).split(u' ', Qt::SkipEmptyParts);
    for (QStringView part : parts) {
        set.insert(part);
    }
    return set;
}

const Words &keywordsOf(Language language)
{
    static const Words none;
    static const Words cpp = words(
        u"alignas alignof asm auto bool break case catch char char16_t char32_t class co_await co_return co_yield concept "
        u"const const_cast consteval constexpr constinit continue decltype default delete do double dynamic_cast else emit "
        u"enum explicit export extern false final float for foreach friend goto if inline int int16_t int32_t int64_t "
        u"int8_t interface long mutable namespace new noexcept nullptr operator override private protected public register "
        u"reinterpret_cast requires return short signals signed size_t sizeof slots static static_assert static_cast struct "
        u"switch template this throw true try typedef typeid typename uint16_t uint32_t uint64_t uint8_t union unsigned "
        u"using virtual void volatile while NULL TRUE FALSE");
    static const Words js = words(
        u"abstract alias any as async await boolean break case catch class component const continue debugger declare default "
        u"delete do else enum export extends false finally for from function get if implements import in instanceof "
        u"interface let new null number of on package pragma private property protected public readonly real required return "
        u"set signal static string super switch this throw true try type typeof undefined url var void while with yield bool "
        u"double int list");
    static const Words python = words(
        u"False None True and as assert async await break case class continue def del elif else except finally for from "
        u"global if import in is lambda match nonlocal not or pass raise return self try while with yield");
    static const Words shell = words(
        u"alias break case cd continue declare do done echo elif else esac eval exec exit export fi for function getopts if "
        u"in local printf read readonly return select set shift source test then trap unset until while");
    static const Words json = words(u"true false null");
    static const Words lisp = words(
        u"and apply atom begin break call-cc car cdr closure cond cons const const-end const-start def define defmacro defun "
        u"defunret else eq event-register-handler eval eval-program fn fun if import in lambda let load-native-lib loop "
        u"loopfor loopforeach loopwhile loopwhile-thd looprange macro map match move-to-flash nil not not-eq or progn quote "
        u"read recv recv-to return self send set setq setvar sleep spawn spawn-trap t trap var yield");
    switch (language) {
    case Language::Cpp: return cpp;
    case Language::JavaScript: return js;
    case Language::Python: return python;
    case Language::Shell: return shell;
    case Language::Json: return json;
    case Language::Lisp: return lisp;
    default: return none;
    }
}

bool isWord(QChar c, bool lisp)
{
    return c.isLetterOrNumber() || c == u'_' || (lisp && QStringView(u"-?!*+/<>=%&~.").contains(c));
}

struct Line {
    QStringView text;
    QList<StyledPart> *parts;

    void add(qsizetype start, qsizetype end, Style style) const
    {
        if (parts && end > start) {
            parts->append({int(start), int(end - start), style});
        }
    }
    bool at(qsizetype pos, QStringView what) const { return text.sliced(pos).startsWith(what); }
};

// Returns the position after the end of the string that goes on at pos, or -1 when it goes on in the next line
qsizetype endOfString(QStringView text, qsizetype pos, QStringView quote)
{
    while (pos < text.size()) {
        if (text[pos] == u'\\') {
            pos += 2;
        } else if (text.sliced(pos).startsWith(quote)) {
            return pos + quote.size();
        } else {
            pos++;
        }
    }
    return -1;
}

quint8 highlightCode(Language language, const Line &line, quint8 state)
{
    const QStringView text = line.text;
    const qsizetype size = text.size();
    const bool lisp = language == Language::Lisp;
    const bool cStyle = language == Language::Cpp || language == Language::JavaScript;
    const bool script = language == Language::Shell || language == Language::Config;
    const Words &keywords = keywordsOf(language);
    qsizetype pos = 0;

    // What the line before left open
    if (state == InComment) {
        qsizetype end = text.indexOf(u"*/");
        pos = end < 0 ? size : end + 2;
        line.add(0, pos, Style::Comment);
        state = end < 0 ? InComment : Normal;
    } else if (state != Normal) {
        const QStringView quote = state == InSingleQuotes ? u"'''" : state == InDoubleQuotes ? u"\"\"\""
                                : state == InBackticks ? u"`" : u"\"";
        qsizetype end = endOfString(text, 0, quote);
        pos = end < 0 ? size : end;
        line.add(0, pos, Style::String);
        state = end < 0 ? state : quint8(Normal);
    } else if (language == Language::Cpp || language == Language::Python) {
        const qsizetype first = size - text.trimmed().size() ? text.indexOf(text.trimmed()) : 0;
        if (first < size && text[first] == (language == Language::Cpp ? u'#' : u'@')) {
            qsizetype end = first + 1;
            while (end < size && (text[end].isLetter() || text[end] == u'_' || text[end] == u'.' || text[end] == u' ')) {
                if (text[end] == u' ' && end > first + 1 && text[end - 1] != u' ') {
                    break;
                }
                end++;
            }
            line.add(first, end, Style::Preprocessor);
            if (text.sliced(first, end - first).endsWith(u"include")) {
                line.add(end, size, Style::String);
                return Normal;
            }
            pos = end;
        }
    }

    while (pos < size) {
        const QChar c = text[pos];
        if (c.isSpace()) {
            pos++;
            continue;
        }

        const bool comment = cStyle ? line.at(pos, u"//") : lisp ? c == u';' : language == Language::Python ? c == u'#'
                           : script && c == u'#' && (pos == 0 || text[pos - 1].isSpace());
        if (comment) {
            line.add(pos, size, Style::Comment);
            return Normal;
        }
        if (cStyle && line.at(pos, u"/*")) {
            const qsizetype end = text.indexOf(u"*/", pos + 2);
            line.add(pos, end < 0 ? size : end + 2, Style::Comment);
            if (end < 0) {
                return InComment;
            }
            pos = end + 2;
            continue;
        }

        if (lisp && line.at(pos, u"\\#")) { // A character, such as \#"
            line.add(pos, std::min(pos + 3, size), Style::String);
            pos += 3;
            continue;
        }
        if (c == u'"' || (c == u'\'' && !lisp && language != Language::Json) || (c == u'`' && language == Language::JavaScript)) {
            const bool triple = language == Language::Python && (line.at(pos, u"\"\"\"") || line.at(pos, u"'''"));
            const QStringView quote = text.sliced(pos, triple ? 3 : 1);
            const qsizetype end = endOfString(text, pos + quote.size(), quote);
            const qsizetype last = end < 0 ? size : std::min(end, size);
            const bool key = language == Language::Json && text.sliced(last).trimmed().startsWith(u':');
            line.add(pos, last, key ? Style::Key : Style::String);
            if (end < 0) {
                return triple ? (c == u'"' ? InDoubleQuotes : InSingleQuotes) : c == u'`' ? InBackticks
                              : lisp ? InString : Normal;
            }
            pos = end;
            continue;
        }

        if (c.isDigit() || (c == u'-' && (lisp || language == Language::Json) && pos + 1 < size && text[pos + 1].isDigit())) {
            qsizetype end = pos + 1;
            while (end < size && (text[end].isLetterOrNumber() || text[end] == u'.'
                                  || (text[end] == u'\'' && cStyle && end + 1 < size && text[end + 1].isLetterOrNumber()))) {
                end++;
            }
            line.add(pos, end, Style::Number);
            pos = end;
            continue;
        }

        if (language == Language::Shell && c == u'$' && pos + 1 < size) {
            qsizetype end = pos + 1;
            if (text[end] == u'{') {
                end = text.indexOf(u'}', end);
                end = end < 0 ? size : end + 1;
            } else if (isWord(text[end], false)) {
                while (end < size && isWord(text[end], false)) {
                    end++;
                }
            } else {
                end += text[end] == u'(' ? 0 : 1;
            }
            line.add(pos, end, Style::Type);
            pos = end;
            continue;
        }

        if (isWord(c, lisp)) {
            qsizetype end = pos + 1;
            while (end < size && isWord(text[end], lisp)) {
                end++;
            }
            const QStringView word = text.sliced(pos, end - pos);
            if (keywords.contains(word)) {
                line.add(pos, end, Style::Keyword);
            } else if (lisp) {
                if (pos > 0 && text[pos - 1] == u'(') {
                    line.add(pos, end, Style::Function);
                }
            } else if (cStyle || language == Language::Python) {
                if (end < size && text[end] == u'(') {
                    line.add(pos, end, Style::Function);
                } else if (c.isUpper()) {
                    line.add(pos, end, Style::Type);
                } else if (language == Language::JavaScript && end < size && text[end] == u':') {
                    line.add(pos, end, Style::Key);
                }
            } else if (language == Language::Config && text.first(pos).trimmed().isEmpty()) {
                const QStringView rest = text.sliced(end).trimmed();
                if (rest.startsWith(u'=') || rest.startsWith(u':') || rest.startsWith(u"+=") || rest.startsWith(u'(')) {
                    line.add(pos, end, rest.startsWith(u'(') ? Style::Function : Style::Key);
                }
            }
            pos = end;
            continue;
        }
        pos++;
    }
    return state; // Still in it when the whole line is in a comment or a string
}

quint8 highlightMarkdown(const Line &line, quint8 state)
{
    const QStringView text = line.text;
    const QStringView trimmed = text.trimmed();
    if (trimmed.startsWith(u"```") || trimmed.startsWith(u"~~~")) {
        line.add(0, text.size(), Style::Preprocessor);
        return state == InCode ? Normal : InCode;
    }
    if (state == InCode) {
        line.add(0, text.size(), Style::String);
        return InCode;
    }
    if (trimmed.startsWith(u'#')) {
        line.add(0, text.size(), Style::Heading);
        return Normal;
    }
    if (trimmed.startsWith(u'>')) {
        line.add(0, text.size(), Style::Comment);
        return Normal;
    }
    qsizetype pos = text.size() - text.trimmed().size() ? text.indexOf(trimmed) : 0;
    if (trimmed.startsWith(u"- ") || trimmed.startsWith(u"* ")) {
        line.add(pos, pos + 1, Style::Keyword);
        pos += 2;
    }
    while (pos < text.size()) {
        qsizetype end = -1;
        Style style = Style::String;
        if (text[pos] == u'`') {
            end = text.indexOf(u'`', pos + 1);
        } else if (line.at(pos, u"**")) {
            end = text.indexOf(u"**", pos + 2);
            end += end < 0 ? 0 : 1;
            style = Style::Heading;
        } else if (line.at(pos, u"](")) {
            end = text.indexOf(u')', pos);
            style = Style::Keyword;
        }
        if (end > pos) {
            line.add(pos, end + 1, style);
            pos = end;
        }
        pos++;
    }
    return Normal;
}

quint8 highlightXml(const Line &line, quint8 state)
{
    const QStringView text = line.text;
    qsizetype pos = 0;
    while (pos < text.size()) {
        if (state == InComment || line.at(pos, u"<!--")) {
            const qsizetype end = text.indexOf(u"-->", pos);
            line.add(pos, end < 0 ? text.size() : end + 3, Style::Comment);
            if (end < 0) {
                return InComment;
            }
            state = Normal;
            pos = end + 3;
        } else if (state == InTag) {
            const QChar c = text[pos];
            qsizetype end = pos + 1;
            if (c == u'"' || c == u'\'') {
                end = text.indexOf(c, pos + 1);
                end = end < 0 ? text.size() : end + 1;
                line.add(pos, end, Style::String);
            } else if (c == u'>') {
                line.add(pos, end, Style::Keyword);
                state = Normal;
            } else if (c.isLetter()) {
                while (end < text.size() && (isWord(text[end], false) || text[end] == u'-' || text[end] == u':')) {
                    end++;
                }
                line.add(pos, end, Style::Key);
            }
            pos = end;
        } else if (text[pos] == u'<') {
            qsizetype end = pos + 1;
            while (end < text.size() && !text[end].isSpace() && text[end] != u'>') {
                end++;
            }
            line.add(pos, end, Style::Keyword);
            state = InTag;
            pos = end;
        } else {
            pos++;
        }
    }
    return state;
}

} // namespace

Language languageOf(const QString &path)
{
    static const QHash<QString, Language> languages = [] {
        QHash<QString, Language> map;
        auto add = [&](const QString &names, Language language) {
            const auto list = names.split(u' ');
            for (const QString &name : list) {
                map.insert(name, language);
            }
        };
        add(u"c cc cpp cxx h hh hpp hxx ino inl ipp m mm java cs go rs glsl vert frag c++ csharp java rust"_s, Language::Cpp);
        add(u"js mjs cjs ts tsx jsx qml javascript typescript"_s, Language::JavaScript);
        add(u"py pyw pyi python"_s, Language::Python);
        add(u"sh bash zsh bashrc profile dockerfile containerfile shell console"_s, Language::Shell);
        add(u"cmake cmakelists.txt pro pri prf qrc.in yml yaml toml ini cfg conf desktop makefile mk mak gitignore "
            u"gitattributes ld service properties"_s, Language::Config);
        add(u"json jsonc"_s, Language::Json);
        add(u"lisp lbm lsp el scm clj clojure scheme lispbm"_s, Language::Lisp);
        add(u"md markdown"_s, Language::Markdown);
        add(u"xml html htm xhtml svg ui qrc ts.xml xsd xsl plist"_s, Language::Xml);
        return map;
    }();
    const QString name = path.section(u'/', -1).toLower();
    const Language byName = languages.value(name);
    return byName != Language::None ? byName : languages.value(name.section(u'.', -1));
}

QString coloredHtml(const QString &code, Language language)
{
    QString html;
    quint8 state = 0;
    const QList<QStringView> lines = QStringView(code).split(u'\n');
    for (qsizetype i = 0; i < lines.size(); i++) {
        // Later parts can be on earlier ones
        QList<StyledPart> parts;
        state = highlightLine(language, lines[i], state, &parts);
        QList<int> styles(lines[i].size(), -1);
        for (const StyledPart &part : std::as_const(parts)) {
            std::fill_n(styles.begin() + part.start, part.length, int(part.style));
        }
        for (qsizetype start = 0, end = 0; start < lines[i].size(); start = end) {
            end = std::find_if(styles.cbegin() + start, styles.cend(), [&](int style) { return style != styles[start]; }) - styles.cbegin();
            const QString part = lines[i].sliced(start, end - start).toString().toHtmlEscaped();
            html += styles[start] < 0 ? part : u"<span style=\"color:%1\">%2</span>"_s.arg(styleColor(Style(styles[start]), colors().dark).name(), part);
        }
        html += i + 1 < lines.size() ? u"\n"_s : QString();
    }
    return html;
}

quint8 highlightLine(Language language, QStringView text, quint8 state, QList<StyledPart> *parts)
{
    const Line line{text, parts};
    switch (language) {
    case Language::None: return Normal;
    case Language::Markdown: return highlightMarkdown(line, state);
    case Language::Xml: return highlightXml(line, state);
    default: return highlightCode(language, line, state);
    }
}

quint8 guessState(Language language, const QList<QStringView> &lines)
{
    const bool xml = language == Language::Xml;
    if (language != Language::Cpp && language != Language::JavaScript && !xml) {
        return Normal;
    }
    // In a comment when it ends before one starts
    for (QStringView line : lines) {
        const qsizetype start = line.indexOf(xml ? u"<!--" : u"/*");
        const qsizetype end = line.indexOf(xml ? u"-->" : u"*/");
        if (start >= 0 || end >= 0) {
            return end >= 0 && (start < 0 || end < start) ? InComment : Normal;
        }
    }
    return Normal;
}

QColor styleColor(Style style, bool dark)
{
    switch (style) {
    case Style::Comment: return dark ? QColor(0xa3, 0xae, 0xb8) : QColor(0x5f, 0x6b, 0x76);
    case Style::String: return dark ? QColor(0xec, 0xb8, 0x86) : QColor(0x9a, 0x48, 0x12);
    case Style::Number: return dark ? QColor(0xc4, 0xb1, 0xf8) : QColor(0x63, 0x3a, 0xb0);
    case Style::Keyword: return dark ? QColor(0x86, 0xbd, 0xfb) : QColor(0x00, 0x4c, 0xb0);
    case Style::Type: return dark ? QColor(0x79, 0xd9, 0xce) : QColor(0x00, 0x68, 0x70);
    case Style::Function: return dark ? QColor(0xec, 0xe0, 0x94) : QColor(0x75, 0x54, 0x00);
    case Style::Preprocessor: return dark ? QColor(0xe0, 0xa8, 0xea) : QColor(0x8f, 0x2d, 0x89);
    case Style::Key: return dark ? QColor(0x86, 0xbd, 0xfb) : QColor(0x00, 0x4c, 0xb0);
    case Style::Heading: return dark ? QColor(0x86, 0xbd, 0xfb) : QColor(0x00, 0x4c, 0xb0);
    }
    return QColor();
}
