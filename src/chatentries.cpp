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

#include "chatentries.h"
#include "dialogs.h"
#include "diffview.h"
#include "pageview.h"
#include "symbols.h"
#include "theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>
#include <functional>

using namespace Qt::StringLiterals;

namespace {

constexpr int mostLines = 16; // Of what a step shows
constexpr int pictureSize = 160;

QString symbolOf(const QString &type)
{
    return type == "read"_L1 ? u"eye"_s : type == "edit"_L1 ? u"edit"_s : type == "search"_L1 ? u"search"_s : type == "execute"_L1 ? u"terminal"_s
           : type == "fetch"_L1 ? u"link"_s : type == "think"_L1 ? u"comment"_s : type == "delete"_L1 ? u"close"_s : type == "move"_L1 ? u"right"_s
           : u"agent"_s;
}

QLabel *plainLabel(const QString &text, const char *name = nullptr)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    if (name) {
        label->setObjectName(QLatin1StringView(name));
    }
    return label;
}

QString fencedCode(const QString &text, const QString &language)
{
    QString fence = u"```"_s;
    while (text.contains(fence)) {
        fence += u'`';
    }
    return fence + language + u'\n' + text + u'\n' + fence;
}

QVBoxLayout *makeColumn(QWidget *widget, int spacing = 4)
{
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    return layout;
}

// As high as its lines
DiffView *makeDiff(const AgentChat::Change &change, int line)
{
    auto *view = new DiffView;
    const Diff diff = diffOf(change.before, change.now, change.path, line);
    view->setCommentable(false);
    view->setDiff(diff);
    view->setFocusPolicy(Qt::ClickFocus);
    const auto fit = [view, lines = int(diff.lines.size())]() {
        view->setFixedHeight(qBound(1, lines, mostLines) * view->fontMetrics().lineSpacing() + 6
                             + (view->horizontalScrollBar()->maximum() > 0 ? view->horizontalScrollBar()->sizeHint().height() : 0));
    };
    QObject::connect(view, &DiffView::resized, view, fit);
    QObject::connect(view->horizontalScrollBar(), &QScrollBar::rangeChanged, view, fit, Qt::QueuedConnection);
    fit();
    return view;
}

} // namespace

QLabel *makePicture(const QImage &image)
{
    auto *label = new QLabel;
    const double ratio = label->devicePixelRatioF();
    QPixmap pixmap = QPixmap::fromImage(image);
    if (image.width() > pictureSize * ratio || image.height() > pictureSize * ratio) {
        pixmap = pixmap.scaled(QSize(pictureSize, pictureSize) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    pixmap.setDevicePixelRatio(ratio);
    label->setPixmap(pixmap);
    label->setToolTip(QObject::tr("%1 × %2 pixels").arg(image.width()).arg(image.height()));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return label;
}

QWidget *makeDetails(const AgentChat::Entry &step, QWidget *parent)
{
    auto *widget = new QWidget(parent);
    QVBoxLayout *layout = makeColumn(widget);
    const auto addText = [&](const QString &markdown) {
        auto *text = new ChatText;
        text->setMostLines(mostLines);
        text->setMarkdown(markdown);
        layout->addWidget(text);
    };
    if (!step.command.isEmpty()) {
        addText(fencedCode(step.command, u"sh"_s));
    }
    for (const AgentChat::Change &change : step.changes) {
        if (step.changes.size() > 1 || change.path != step.path) {
            layout->addWidget(plainLabel(visibleText(QDir::toNativeSeparators(change.path)), "hint"));
        }
        layout->addWidget(makeDiff(change, step.changes.size() == 1 ? step.line : 0));
    }
    if (!step.output.isEmpty() && step.changes.isEmpty()) {
        addText(step.output);
    }
    for (const QImage &picture : step.pictures) {
        layout->addWidget(makePicture(picture));
    }
    if (layout->isEmpty() && !step.input.isEmpty()) {
        addText(fencedCode(step.input, u"json"_s));
    }
    if (layout->isEmpty()) {
        layout->addWidget(plainLabel(QObject::tr("Nothing more is known about it"), "hint"));
    }
    return widget;
}

// ---- Text ----

ChatText::ChatText(QWidget *parent) : QTextBrowser(parent)
{
    setOpenLinks(false);
    setAcceptDrops(false); // They go to the chat
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    document()->setDocumentMargin(0);
    document()->setIndentWidth(22);
}

void ChatText::setMarkdown(const QString &text)
{
    if (text != mText) {
        mText = text;
        showAgain();
    }
}

void ChatText::showAgain()
{
    MarkdownPage page = renderMarkdown(mText, pageLook());
    static const QRegularExpression pictures(u"<img src=\"picture:(\\d+)\">"_s);
    QString html;
    qsizetype pos = 0;
    for (auto it = pictures.globalMatchView(page.html); it.hasNext();) { // Only their names
        const QRegularExpressionMatch match = it.next();
        const MarkdownPage::Picture picture = page.pictures.value(match.capturedView(1).toInt());
        html += QStringView(page.html).sliced(pos, match.capturedStart() - pos) + u"<i>["_s
                + (picture.alt.isEmpty() ? picture.address : picture.alt).toHtmlEscaped() + u"]</i>"_s;
        pos = match.capturedEnd();
    }
    setHtml(html + QStringView(page.html).sliced(pos));
    fit();
}

void ChatText::fit()
{
    int height = qCeil(document()->size().height());
    if (mMostLines > 0) {
        const int most = mMostLines * fontMetrics().lineSpacing();
        setVerticalScrollBarPolicy(height > most ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        height = qMin(height, most);
    }
    setFixedHeight(qMax(1, height));
}

QVariant ChatText::loadResource(int, const QUrl &)
{
    return QByteArray(); // Without any answer the document opens files itself
}

void ChatText::resizeEvent(QResizeEvent *event)
{
    QTextBrowser::resizeEvent(event);
    if (event->size().width() != event->oldSize().width()) {
        fit();
    }
}

void ChatText::changeEvent(QEvent *event)
{
    // As in PageView, the text has sizes of its own
    if (event->type() != QEvent::FontChange && event->type() != QEvent::ApplicationFontChange) {
        QTextBrowser::changeEvent(event);
    }
}

void ChatText::mousePressEvent(QMouseEvent *event)
{
    mPressed = event->button() == Qt::LeftButton ? anchorAt(event->position().toPoint()) : QString();
    mPressedAt = event->position().toPoint();
    QTextBrowser::mousePressEvent(event);
}

void ChatText::mouseReleaseEvent(QMouseEvent *event)
{
    QTextBrowser::mouseReleaseEvent(event);
    const QString link = std::exchange(mPressed, QString());
    const bool isClick = (event->position().toPoint() - mPressedAt).manhattanLength() < QApplication::startDragDistance(); // Or it selects
    if (event->button() == Qt::LeftButton && isClick && !link.isEmpty()) {
        emit linkClicked(link);
    }
}

bool ChatText::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) { // The text of a link can say something else than where it goes
        const auto *help = static_cast<QHelpEvent *>(event);
        const QString link = anchorAt(viewport()->mapFrom(this, help->pos()));
        link.isEmpty() ? QToolTip::hideText() : QToolTip::showText(help->globalPos(), plainTip(visibleText(link)), this);
        return true;
    }
    return QTextBrowser::event(event);
}

// ---- An entry ----

ChatEntryView::ChatEntryView(const AgentChat::Entry &entry, const QString &folder, QWidget *parent)
    : QFrame(parent), mEntry(entry), mFolder(folder), mLayout(makeColumn(this))
{
    using Entry = AgentChat::Entry;
    if (entry.kind == Entry::User) {
        setObjectName(u"chatUser"_s);
        mLayout->setContentsMargins(10, 6, 10, 6);
        if (!entry.text.isEmpty()) {
            mPlain = plainLabel(entry.text);
            mLayout->addWidget(mPlain);
        }
        if (!entry.pictures.isEmpty()) {
            auto *row = new QHBoxLayout;
            for (const QImage &picture : entry.pictures) {
                row->addWidget(makePicture(picture));
            }
            row->addStretch();
            mLayout->addLayout(row);
        }
        for (const QString &file : entry.files) {
            mLayout->addWidget(plainLabel(visibleText(QDir::toNativeSeparators(file)), "hint"));
        }
    } else if (entry.kind == Entry::Info) {
        mLayout->addWidget(plainLabel(entry.text, "hint"));
    } else if (entry.kind == Entry::Agent) {
        mText = new ChatText;
        mText->setMarkdown(entry.text);
        connect(mText, &ChatText::linkClicked, this, &ChatEntryView::linkClicked);
        mLayout->addWidget(mText);
    } else {
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        mHead = new QToolButton;
        mHead->setObjectName(u"chatStep"_s);
        mHead->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mHead->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); // Titles can be long
        mHead->setMaximumWidth(QWIDGETSIZE_MAX);
        mCounts = new QLabel;
        mStatus = new QLabel;
        mPlace = new QToolButton;
        mPlace->setObjectName(u"chatPlace"_s);
        mPlace->setText(tr("Show"));
        row->addWidget(mHead, 1);
        row->addWidget(mCounts);
        row->addWidget(mStatus);
        row->addWidget(mPlace);
        mLayout->addLayout(row);
        connect(mHead, &QToolButton::clicked, this, [this]() { setOpen(!mMore); });
        connect(mPlace, &QToolButton::clicked, this, [this]() { emit fileWanted(mEntry.path, mEntry.line); });
        updateStep();
    }
}

void ChatEntryView::setEntry(const AgentChat::Entry &entry)
{
    mEntry = entry;
    if (mText) {
        mText->setMarkdown(entry.text);
    } else if (mHead) {
        updateStep();
        if (mMore) {
            setOpen(false);
            setOpen(true);
        }
    }
}

void ChatEntryView::setAsking(const QStringList &steps)
{
    const bool asks = mEntry.kind == AgentChat::Entry::Step && steps.contains(mEntry.id);
    if (asks != mAsks) {
        mAsks = asks;
        updateStep();
    }
}

void ChatEntryView::updateStep()
{
    const bool isThought = mEntry.kind == AgentChat::Entry::Thought;
    const QString title = isThought ? tr("Thinking: %1").arg(mEntry.text.simplified()) : mEntry.text.simplified();
    mHead->setIcon(symbolIcon(isThought ? u"comment"_s : symbolOf(mEntry.type)));
    mHead->setText(QString(title.left(300)).replace(u'&', "&&"_L1));
    mHead->setToolTip(plainTip(title.left(1000)));
    int added = 0, removed = 0;
    for (const AgentChat::Change &change : std::as_const(mEntry.changes)) {
        const QList<DiffLine> lines = diffOf(change.before, change.now, QString(), 0).lines;
        added += int(std::count_if(lines.cbegin(), lines.cend(), [](const DiffLine &line) { return line.kind == DiffLine::Added; }));
        removed += int(std::count_if(lines.cbegin(), lines.cend(), [](const DiffLine &line) { return line.kind == DiffLine::Removed; }));
    }
    mCounts->setVisible(added + removed > 0);
    mCounts->setText(u"<span style='color:%1'>+%2</span> <span style='color:%3'>−%4</span>"_s.arg(colors().added.name()).arg(added)
                     .arg(colors().removed.name()).arg(removed));
    const QString &status = mEntry.status;
    mStatus->setText(isThought || status == "completed"_L1 ? QString() : status == "failed"_L1 ? tr("failed")
                     : status == "cancelled"_L1 ? tr("stopped") : mAsks ? tr("asks you") : tr("running"));
    mStatus->setVisible(!mStatus->text().isEmpty());
    mStatus->setObjectName(status == "failed"_L1 ? u"chatFailed"_s : status == "cancelled"_L1 ? u"hint"_s : u"chatRunning"_s);
    mStatus->style()->unpolish(mStatus);
    mStatus->style()->polish(mStatus);
    mPlace->setVisible(!mEntry.path.isEmpty() && QFileInfo(mEntry.path).isFile());
    mPlace->setToolTip(plainTip(tr("Show %1 in this window").arg(visibleText(QDir::toNativeSeparators(mEntry.path)))));
}

void ChatEntryView::setOpen(bool open)
{
    delete mMore;
    mMore = nullptr;
    if (open) {
        if (mEntry.kind == AgentChat::Entry::Thought) {
            auto *text = new ChatText;
            text->setMarkdown(mEntry.text);
            connect(text, &ChatText::linkClicked, this, &ChatEntryView::linkClicked);
            mMore = text;
        } else {
            mMore = makeDetails(mEntry);
            for (const ChatText *text : mMore->findChildren<ChatText *>()) {
                connect(text, &ChatText::linkClicked, this, &ChatEntryView::linkClicked);
            }
        }
        mLayout->addWidget(mMore);
    }
}

void ChatEntryView::showAgain()
{
    if (mText) {
        mText->showAgain();
    } else if (mHead) {
        setEntry(mEntry);
    }
}

// ---- A question ----

ChatQuestion::ChatQuestion(const AgentChat::Question &question, const AgentChat::Entry *step, const QString &agent, QWidget *parent)
    : QFrame(parent), mId(question.id)
{
    setObjectName(u"chatQuestion"_s);
    QVBoxLayout *layout = makeColumn(this, 6);
    layout->setContentsMargins(10, 8, 10, 8);
    const QString what = !question.fields.isEmpty() ? question.text
                         : step && !step->command.isEmpty() ? tr("%1 wants to run this").arg(agent) // The title is the start of it
                         : tr("%1 asks: %2").arg(agent, step ? step->text : question.text);
    layout->addWidget(plainLabel(what.trimmed(), "chatAsks"));
    if (step && question.fields.isEmpty()) {
        if (!step->path.isEmpty()) { // All of it, as the title only has the name
            layout->addWidget(plainLabel(visibleText(QDir::toNativeSeparators(step->path)), "hint"));
        }
        layout->addWidget(makeDetails(*step));
    }
    question.fields.isEmpty() ? addChoices(question, layout) : addForm(question, layout);
}

void ChatQuestion::addChoices(const AgentChat::Question &question, QBoxLayout *layout)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    for (const AgentChat::Choice &choice : question.choices) {
        auto *button = new QPushButton(QString(choice.name).replace(u'&', "&&"_L1));
        button->setAutoDefault(false);
        setStyleProperty(button, "primary", choice.about == "allow_once"_L1);
        connect(button, &QPushButton::clicked, this, [this, value = choice.value]() { emit chosen(value); });
        row->addWidget(button);
    }
    row->addStretch();
    layout->addLayout(row);
}

void ChatQuestion::addForm(const AgentChat::Question &question, QBoxLayout *layout)
{
    using Field = AgentChat::Question::Field;
    QList<std::pair<QString, std::function<QJsonValue()>>> values;
    for (const Field &field : question.fields) {
        if (field.type != Field::Switch) {
            layout->addWidget(plainLabel(field.title, "chatField"));
        }
        if (field.type == Field::One || field.type == Field::Several) {
            QList<QAbstractButton *> buttons;
            auto *group = new QButtonGroup(this);
            group->setExclusive(field.type == Field::One);
            for (const AgentChat::Choice &choice : field.choices) {
                const QString text = QString(choice.name).replace(u'&', "&&"_L1);
                QAbstractButton *button = field.type == Field::One ? static_cast<QAbstractButton *>(new QRadioButton(text)) : new QCheckBox(text);
                group->addButton(button);
                buttons.append(button);
                layout->addWidget(button);
                if (!choice.about.isEmpty()) {
                    QLabel *about = plainLabel(choice.about, "hint");
                    about->setIndent(18);
                    layout->addWidget(about);
                }
            }
            values.append({field.name, [buttons, field]() {
                QJsonArray chosen;
                for (qsizetype i = 0; i < buttons.size(); i++) {
                    if (buttons[i]->isChecked()) {
                        chosen.append(field.choices[i].value);
                    }
                }
                return chosen.isEmpty() ? QJsonValue() : field.type == Field::One ? chosen[0] : QJsonValue(chosen);
            }});
        } else if (field.type == Field::Switch) {
            auto *box = new QCheckBox(field.title);
            box->setToolTip(plainTip(field.about));
            layout->addWidget(box);
            values.append({field.name, [box]() { return QJsonValue(box->isChecked()); }});
        } else {
            auto *edit = new QLineEdit;
            edit->setPlaceholderText(field.about);
            layout->addWidget(edit);
            values.append({field.name, [edit, isNumber = field.type == Field::Number]() {
                const QString text = edit->text().trimmed();
                return text.isEmpty() ? QJsonValue() : isNumber ? QJsonValue(text.toDouble()) : QJsonValue(text);
            }});
        }
    }
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    auto *send = new QPushButton(tr("Answer"));
    send->setAutoDefault(false);
    setStyleProperty(send, "primary", true);
    connect(send, &QPushButton::clicked, this, [this, values]() {
        QJsonObject fields;
        for (const auto &[name, value] : values) {
            if (const QJsonValue one = value(); !one.isNull()) {
                fields.insert(name, one);
            }
        }
        emit filled(fields);
    });
    auto *skip = new QPushButton(tr("Skip"));
    skip->setAutoDefault(false);
    skip->setToolTip(tr("Go on without an answer"));
    connect(skip, &QPushButton::clicked, this, &ChatQuestion::skipped);
    row->addWidget(send);
    row->addWidget(skip);
    row->addStretch();
    layout->addLayout(row);
}
