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

#include "markdown.h"
#include "md4c/md4c.h"
#include <QRegularExpression>
#include <QSet>

using namespace Qt::StringLiterals;

namespace {

constexpr int deepest = 8; // Tables in each other, as the time that Qt needs doubles with each one
constexpr int sizesOfHeadings[] = {180, 145, 120, 108, 100, 100}; // In percent of the text

// What an attribute has in it, already escaped for HTML
QString attribute(const MD_ATTRIBUTE &value)
{
    QString html;
    for (int i = 0; value.substr_offsets && value.substr_offsets[i] < value.size; i++) {
        const MD_OFFSET start = value.substr_offsets[i];
        const QString part = QString::fromUtf8(value.text + start, value.substr_offsets[i + 1] - start);
        html += value.substr_types[i] == MD_TEXT_ENTITY ? part : part.toHtmlEscaped();
    }
    return html;
}

QString plain(const QString &html)
{
    QString text = html;
    return text.replace("&lt;"_L1, "<"_L1).replace("&gt;"_L1, ">"_L1).replace("&quot;"_L1, "\""_L1).replace("&amp;"_L1, "&"_L1);
}

class Renderer
{
public:
    Renderer(const QByteArray &text, int firstLine, const MarkdownLook &look, MarkdownPage &page)
        : mText(text), mLook(look), mPage(page), mLine(firstLine) {}

    void render()
    {
        MD_PARSER parser{};
        parser.flags = mLook.hasHtml ? MD_DIALECT_GITHUB : MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
        parser.enter_block = [](MD_BLOCKTYPE type, void *detail, void *self) {
            static_cast<Renderer *>(self)->enterBlock(type, detail);
            return 0;
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void *detail, void *self) {
            static_cast<Renderer *>(self)->leaveBlock(type, detail);
            return 0;
        };
        parser.enter_span = [](MD_SPANTYPE type, void *detail, void *self) {
            static_cast<Renderer *>(self)->enterSpan(type, detail);
            return 0;
        };
        parser.leave_span = [](MD_SPANTYPE type, void *detail, void *self) {
            static_cast<Renderer *>(self)->leaveSpan(type, detail);
            return 0;
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR *text, MD_SIZE size, void *self) {
            static_cast<Renderer *>(self)->addText(type, text, size);
            return 0;
        };
        md_parse(mText.constData(), MD_SIZE(mText.size()), &parser, this);
    }

private:
    const QByteArray &mText;
    const MarkdownLook &mLook;
    MarkdownPage &mPage;

    int mLine;
    qsizetype mLinePos = 0; // Up to where the lines are counted
    bool mWantsLine = false; // The next text is the first one of a block

    QList<qsizetype> mQuotes; // Where the content of each one starts
    int mTables = 0; // In each other, for quotes and from HTML
    int mLists = 0; // In each other
    qsizetype mParagraph = 0;
    bool mHasText = false; // And not only pictures
    QString mPlain; // Of a heading
    QString mCode;
    QString mHtml;
    bool mInCode = false;
    bool mInHtml = false;
    int mPictureDepth = 0;
    QString mAlt;
    QSet<QString> mAnchors;

    void add(QLatin1StringView html) { mPage.html += html; }
    void add(const QString &html) { mPage.html += html; }

    void countLines(const char *text)
    {
        // Entities and spaces can be somewhere else than in the text
        if (text < mText.constData() || text >= mText.constData() + mText.size()) {
            return;
        }
        const qsizetype pos = text - mText.constData();
        if (pos > mLinePos) {
            mLine += int(std::count(mText.cbegin() + mLinePos, mText.cbegin() + pos, '\n'));
            mLinePos = pos;
        }
        if (mWantsLine) {
            mWantsLine = false;
            add(u"<a name=\"line:%1\"></a>"_s.arg(mPage.blockLines.size() % MarkdownPage::differentAnchors));
            mPage.blockLines.append(mLine);
        }
    }

    void enterBlock(MD_BLOCKTYPE type, void *detail)
    {
        switch (type) {
        case MD_BLOCK_QUOTE:
            // Qt has borders only for the cells of tables
            if (mTables < deepest) {
                mTables++;
                add("<table class=\"quote\" width=\"100%\"><tr><td class=\"quote\">"_L1);
                mQuotes.append(mPage.html.size());
            } else {
                mQuotes.append(-1);
            }
            break;
        case MD_BLOCK_UL: add(mLists++ > 0 ? "<ul class=\"inner\">"_L1 : "<ul>"_L1); break;
        case MD_BLOCK_OL: 
            add(u"<ol%1 start=\"%2\">"_s.arg(mLists++ > 0 ? " class=\"inner\""_L1 : ""_L1).arg(static_cast<MD_BLOCK_OL_DETAIL *>(detail)->start));
            break;
        case MD_BLOCK_LI: {
            const auto *item = static_cast<MD_BLOCK_LI_DETAIL *>(detail);
            add(!item->is_task ? "<li>"_L1 : item->task_mark == ' ' ? "<li class=\"unchecked\">"_L1 : "<li class=\"checked\">"_L1);
            mWantsLine = true;
            break;
        }
        case MD_BLOCK_HR: add("<hr>"_L1); break;
        case MD_BLOCK_H:
            add(u"<h%1>"_s.arg(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level));
            mParagraph = mPage.html.size();
            mPlain.clear();
            mWantsLine = true;
            break;
        case MD_BLOCK_CODE:
            mInCode = true;
            mCode.clear();
            add("<table class=\"code\" width=\"100%\"><tr><td class=\"code\">"_L1);
            mWantsLine = true;
            break;
        case MD_BLOCK_HTML:
            mInHtml = true;
            mHtml.clear();
            break;
        case MD_BLOCK_P:
            mParagraph = mPage.html.size();
            mHasText = false;
            mWantsLine = true;
            break;
        case MD_BLOCK_TABLE: add("<table class=\"grid\">"_L1); break;
        case MD_BLOCK_TR: add("<tr>"_L1); break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            const MD_ALIGN align = static_cast<MD_BLOCK_TD_DETAIL *>(detail)->align;
            add(u"<%1 align=\"%2\">"_s.arg(type == MD_BLOCK_TH ? "th"_L1 : "td"_L1,
                                           align == MD_ALIGN_CENTER ? "center"_L1 : align == MD_ALIGN_RIGHT ? "right"_L1 : "left"_L1));
            mWantsLine = true;
            break;
        }
        default: break;
        }
    }

    void leaveBlock(MD_BLOCKTYPE type, void *detail)
    {
        mWantsLine = false;
        switch (type) {
        case MD_BLOCK_QUOTE: {
            const qsizetype start = mQuotes.takeLast();
            if (start >= 0) {
                finishQuote(start);
                add("</td></tr></table>"_L1);
                mTables--;
            }
            break;
        }
        case MD_BLOCK_UL: add("</ul>"_L1); mLists--; break;
        case MD_BLOCK_OL: add("</ol>"_L1); mLists--; break;
        case MD_BLOCK_LI: add("</li>"_L1); break;
        case MD_BLOCK_H: {
            const int level = int(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level);
            const QString anchor = anchorFor(mPlain);
            mPage.html.insert(mParagraph, u"<a name=\"%1\"></a>"_s.arg(anchor.toHtmlEscaped()));
            mPage.headings.append({level, mPlain.simplified(), anchor, mLine});
            add(u"</h%1>"_s.arg(level));
            break;
        }
        case MD_BLOCK_CODE: {
            mInCode = false;
            if (mCode.endsWith(u'\n')) {
                mCode.chop(1);
            }
            const QString info = plain(attribute(static_cast<MD_BLOCK_CODE_DETAIL *>(detail)->lang));
            add("<span>"_L1);
            add(mLook.colorCode ? mLook.colorCode(mCode, info) : mCode.toHtmlEscaped());
            add("</span></td></tr></table>"_L1);
            break;
        }
        case MD_BLOCK_HTML:
            mInHtml = false;
            addHtml(mHtml);
            break;
        case MD_BLOCK_P: {
            // Taller lines are for text, and would only make a gap below a picture
            const bool onlyPicture = !mHasText && mPage.html.size() > mParagraph;
            mPage.html.insert(mParagraph, onlyPicture ? "<p class=\"picture\">"_L1 : "<p>"_L1);
            add("</p>"_L1);
            break;
        }
        case MD_BLOCK_TABLE: add("</table>"_L1); break;
        case MD_BLOCK_TR: add("</tr>"_L1); break;
        case MD_BLOCK_TH: add("</th>"_L1); break;
        case MD_BLOCK_TD: add("</td>"_L1); break;
        default: break;
        }
    }

    void enterSpan(MD_SPANTYPE type, void *detail)
    {
        if (type == MD_SPAN_IMG) {
            mPictureDepth++;
            mAlt.clear();
        }
        if (mPictureDepth > 0) {
            return;
        }
        switch (type) {
        case MD_SPAN_EM: add("<i>"_L1); break;
        case MD_SPAN_STRONG: add("<b>"_L1); break;
        case MD_SPAN_DEL: add("<s>"_L1); break;
        case MD_SPAN_CODE: add("<code>"_L1); break;
        case MD_SPAN_A: add(u"<a href=\"%1\">"_s.arg(attribute(static_cast<MD_SPAN_A_DETAIL *>(detail)->href))); break;
        default: break;
        }
    }

    void leaveSpan(MD_SPANTYPE type, void *detail)
    {
        if (type == MD_SPAN_IMG) {
            mPictureDepth--;
            if (mPictureDepth == 0) {
                addPicture(plain(attribute(static_cast<MD_SPAN_IMG_DETAIL *>(detail)->src)), mAlt, 0);
            }
            return;
        }
        if (mPictureDepth > 0) {
            return;
        }
        switch (type) {
        case MD_SPAN_EM: add("</i>"_L1); break;
        case MD_SPAN_STRONG: add("</b>"_L1); break;
        case MD_SPAN_DEL: add("</s>"_L1); break;
        case MD_SPAN_CODE: add("</code>"_L1); break;
        case MD_SPAN_A: add("</a>"_L1); break;
        default: break;
        }
    }

    void addText(MD_TEXTTYPE type, const char *start, MD_SIZE size)
    {
        const QString text = QString::fromUtf8(start, size);
        if (mInHtml) {
            countLines(start);
            mHtml += text;
            return;
        }
        if (mPictureDepth > 0) {
            mAlt += type == MD_TEXT_SOFTBR || type == MD_TEXT_BR ? u" "_s : text;
            return;
        }
        countLines(start);
        if (mInCode) {
            mCode += text;
            return;
        }
        switch (type) {
        case MD_TEXT_NULLCHAR: add(QString(QChar::ReplacementCharacter)); break;
        case MD_TEXT_BR: add("<br>"_L1); break;
        case MD_TEXT_SOFTBR: add("\n"_L1); mPlain += u' '; break;
        case MD_TEXT_ENTITY: add(text); mPlain += plain(text); mHasText = true; break;
        case MD_TEXT_HTML: addHtml(text); break;
        default:
            add(text.toHtmlEscaped());
            mPlain += text;
            mHasText |= !text.trimmed().isEmpty();
            break;
        }
    }

    QString withoutDeepTables(const QString &html)
    {
        static const QRegularExpression table(u"<(/?)table\\b[^>]*>?"_s, QRegularExpression::CaseInsensitiveOption);
        QString result;
        qsizetype pos = 0;
        for (auto it = table.globalMatchView(html); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            const bool ends = match.hasCaptured(1) && !match.capturedView(1).isEmpty();
            const bool stays = ends || mTables < deepest;
            mTables = ends ? qMax(int(mQuotes.size()), mTables - 1) : qMin(deepest, mTables + 1);
            result += QStringView(html).sliced(pos, (stays ? match.capturedEnd() : match.capturedStart()) - pos);
            pos = match.capturedEnd();
        }
        return pos == 0 ? html : result + QStringView(html).sliced(pos);
    }

    // HTML in the text stays as it is, apart from its pictures and what is not for reading
    void addHtml(QString html)
    {
        static const QRegularExpression hidden(u"<(script|style)\\b.*?(</\\1>|$)|<!--.*?(-->|$)"_s,
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression picture(u"<img\\b([^>]*)>"_s, QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression value(u"\\b(src|alt|width)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'>]+))"_s,
                                              QRegularExpression::CaseInsensitiveOption);
        html.remove(hidden);
        html = withoutDeepTables(html);
        qsizetype pos = 0;
        for (auto it = picture.globalMatch(html); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            QString src, alt, width;
            for (auto values = value.globalMatch(match.captured(1)); values.hasNext();) {
                const QRegularExpressionMatch one = values.next();
                const QString name = one.captured(1).toLower();
                (name == "src"_L1 ? src : name == "alt"_L1 ? alt : width) = plain(one.captured(2) + one.captured(3) + one.captured(4));
            }
            add(html.sliced(pos, match.capturedStart() - pos));
            addPicture(src, alt, width.endsWith(u'%') ? 0 : width.remove("px"_L1).toInt());
            pos = match.capturedEnd();
        }
        add(html.sliced(pos));
    }

    void addPicture(const QString &address, const QString &alt, int width)
    {
        static const QRegularExpression online(u"^(https?:)?//"_s, QRegularExpression::CaseInsensitiveOption);
        if (online.match(address).hasMatch()) {
            // Reading a page does not tell others about it
            add(u"<a href=\"%1\">%2</a> "_s.arg(address.toHtmlEscaped(), (alt.isEmpty() ? address.section(u'/', -1) : alt).toHtmlEscaped()));
            mHasText = true;
            return;
        }
        add(u"<img src=\"picture:%1\">"_s.arg(mPage.pictures.size()));
        mPage.pictures.append({address, alt, width});
    }

    // A quote that starts with [!NOTE] is a note, with a color and a title
    void finishQuote(qsizetype start)
    {
        static const QRegularExpression kind(u"^(<p>(?:<a name=\"[^\"]*\"></a>)?)\\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\\]\\s*"_s,
                                             QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch match = kind.matchView(QStringView(mPage.html).sliced(start));
        if (!match.hasMatch()) {
            return;
        }
        const QString name = match.captured(2).toLower();
        const QString title = match.captured(1) + u"<b class=\"%1\">%2</b>"_s.arg(name, name.at(0).toUpper() + name.sliced(1));
        const bool alone = QStringView(mPage.html).sliced(start + match.capturedEnd()).startsWith("</p>"_L1);
        mPage.html.replace(start, match.capturedLength(), title + (alone ? QString() : u"</p><p>"_s));
        const auto cell = "\"quote\">"_L1;
        mPage.html.replace(start - cell.size(), cell.size(), u"\"quote %1\">"_s.arg(name));
    }

    // As on GitHub, so that links between pages work here too
    QString anchorFor(const QString &heading)
    {
        QString name;
        for (const QChar c : heading.trimmed().toLower()) {
            if (c.isLetterOrNumber() || c.isMark() || c == u'_' || c == u'-') {
                name += c;
            } else if (c == u' ') {
                name += u'-';
            }
        }
        QString anchor = name;
        for (int i = 1; mAnchors.contains(anchor); i++) {
            anchor = name + u'-' + QString::number(i);
        }
        mAnchors.insert(anchor);
        return anchor;
    }
};

QString styleFor(const MarkdownLook &look)
{
    QString css = u"body { color: %1; font-size: %2pt; }"_s.arg(look.text.name()).arg(look.size);
    for (int i = 0; i < 6; i++) {
        css += u"h%1 { color: %2; font-size: %3pt; font-weight: %4; margin-top: %5px; margin-bottom: 6px; }"_s.arg(i + 1)
                   .arg((i < 5 ? look.title : look.muted).name()).arg(look.size * sizesOfHeadings[i] / 100).arg(i == 0 ? 500 : 600)
                   .arg(i == 0 ? 8 : i == 1 ? 22 : 16);
    }
    css += u"hr { background-color: %1; }"_s.arg(look.line.name());
    css += u"p { margin-top: 0px; margin-bottom: 9px; line-height: 125%; } p.picture { line-height: 100%; }"
           "ul, ol { margin-top: 0px; margin-bottom: 9px; } ul.inner, ol.inner { margin-top: 0px; margin-bottom: 0px; }"
           "li { margin-top: 0px; margin-bottom: 3px; line-height: 125%; }"
           "a { color: %1; text-decoration: none; } b { color: %2; }"
           "code { font-family: '%3'; font-size: %4pt; background-color: %5; }"
           "table { border-collapse: collapse; margin-top: 2px; margin-bottom: 11px; }"
           "th, td { border: 1px solid %6; padding: 4px 9px; }"
           "th { background-color: %7; color: %2; font-weight: 600; }"_s.arg(look.link.name(), look.title.name(), look.codeFont)
               .arg(look.size * 0.94).arg(look.codeBack.name(), look.line.name(), look.headBack.name());
    css += u"td.code { border: none; background-color: %1; padding: 7px 11px; white-space: pre-wrap; font-family: '%2'; font-size: %3pt; }"
           "td.quote { border: none; border-left: 3px solid %4; padding: 2px 12px; }"_s.arg(look.codeBack.name(), look.codeFont)
               .arg(look.size * 0.94).arg(look.line.name());
    const QList<std::pair<QString, QColor>> notes{{u"note"_s, look.note}, {u"tip"_s, look.tip}, {u"important"_s, look.important},
                                                  {u"warning"_s, look.warning}, {u"caution"_s, look.caution}};
    for (const auto &[name, color] : notes) {
        css += u"td.%1 { border-left-color: %2; } b.%1 { color: %2; }"_s.arg(name, color.name());
    }
    return css;
}

} // namespace

MarkdownPage renderMarkdown(const QString &text, const MarkdownLook &look)
{
    // Pages of a documentation can start with their title and keywords between two lines with ---
    static const QRegularExpression front(u"^---\\n(?:[\\w-]+:.*\\n|[ \\t-].*\\n)+---[ \\t]*(\\n|$)"_s);
    MarkdownPage page;
    const QRegularExpressionMatch match = front.match(text, 0, QRegularExpression::NormalMatch,
                                                      QRegularExpression::AnchorAtOffsetMatchOption);
    const int skipped = match.hasMatch() && look.hasHtml ? int(match.capturedEnd()) : 0;
    const QByteArray body = QStringView(text).sliced(skipped).toUtf8();
    page.html = u"<html><head><style>%1</style></head><body>"_s.arg(styleFor(look));
    Renderer(body, 1 + int(QStringView(text).first(skipped).count(u'\n')), look, page).render();
    page.html += "</body></html>"_L1;
    return page;
}
