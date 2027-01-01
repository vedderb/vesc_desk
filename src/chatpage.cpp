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

#include "chatpage.h"
#include "chatentries.h"
#include "dialogs.h"
#include "menus.h"
#include "remotechat.h"
#include "symbols.h"
#include "theme.h"
#include "tools.h"
#include "usagepanel.h"
#include <QAbstractItemView>
#include <QActionGroup>
#include <QApplication>
#include <QBoxLayout>
#include <QCompleter>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {

constexpr int widest = 860; // Longer lines are hard to read
constexpr int atOnce = 150; // Entries that are shown. Each one is a widget.
constexpr int mostShown = 250; // Each one also takes time when the text size is changed
constexpr int changedMs = 50; // Text comes in very small parts
constexpr int mostLines = 9; // Of the input
constexpr qint64 largestFile = 30 * 1024 * 1024; // Of a picture

// It gets a new style more than once when the text size is changed, and QScrollArea lays out everything in it each time. That took
// seconds with long chats, so it is done once here, after all of them, and not before it is shown.
class EntryArea : public QScrollArea
{
protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::LayoutRequest && !isVisible()) {
            mIsOld = true;
            return true;
        } else if (event->type() == QEvent::StyleChange || (event->type() == QEvent::Show && mIsOld)) {
            if (event->type() == QEvent::Show) {
                mIsOld = false;
            }
            QApplication::postEvent(this, new QEvent(QEvent::LayoutRequest)); // Qt only keeps one of them
            return QAbstractScrollArea::event(event);
        }
        return QScrollArea::event(event);
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == widget() && event->type() == QEvent::LayoutRequest && !isVisible()) {
            mIsOld = true;
            return false;
        }
        return QScrollArea::eventFilter(object, event);
    }

private:
    bool mIsOld = false;
};

QVBoxLayout *makeColumn(int spacing)
{
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    return layout;
}

void clear(QBoxLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (item->widget()) {
            removeWidget(item->widget());
        }
        delete item;
    }
}

bool canBeSent(const QString &path) // As a picture
{
    static const QList<QByteArray> formats{"png", "jpeg", "gif", "webp", "bmp"};
    return QFileInfo(path).size() <= largestFile && formats.contains(QImageReader::imageFormat(path));
}

// "10:42" today, and otherwise the day
QString shortTime(const QDateTime &time)
{
    return time.date() == QDate::currentDate() ? QLocale().toString(time.time(), QLocale::ShortFormat) : QLocale().toString(time.date(), u"d MMM"_s);
}

} // namespace

// ---- The input ----

ChatInput::ChatInput(QWidget *parent) : QPlainTextEdit(parent), mCompleter(new QCompleter(this))
{
    setObjectName(u"chatInput"_s);
    setFrameShape(QFrame::NoFrame);
    setAcceptDrops(false); // All of the chat takes them
    setTabChangesFocus(true);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    document()->setDocumentMargin(2);
    mCompleter->setWidget(this);
    mCompleter->setModel(new QStandardItemModel(mCompleter));
    mCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    mCompleter->setFilterMode(Qt::MatchContains);
    mCompleter->setCompletionRole(Qt::UserRole);
    connect(mCompleter, qOverload<const QModelIndex &>(&QCompleter::activated), this, [this](const QModelIndex &index) {
        setPlainText(u'/' + index.data(Qt::UserRole).toString() + u' ');
        moveCursor(QTextCursor::End);
    });
    connect(this, &QPlainTextEdit::textChanged, this, [this]() {
        fit();
        complete();
    });
}

void ChatInput::setCommands(const QList<AgentChat::Choice> &commands)
{
    mCommands = commands;
}

void ChatInput::complete()
{
    const QString text = toPlainText();
    static const QRegularExpression slash(u"^/\\S*$"_s);
    if (!hasFocus() || mCommands.isEmpty() || !slash.match(text).hasMatch()) {
        mCompleter->popup()->hide();
        return;
    }
    auto *model = static_cast<QStandardItemModel *>(mCompleter->model());
    model->clear();
    for (const AgentChat::Choice &command : std::as_const(mCommands)) {
        auto *item = new QStandardItem(u'/' + command.name + (command.about.isEmpty() ? QString() : u"   "_s + command.about.left(100)));
        item->setData(command.value, Qt::UserRole);
        model->appendRow(item);
    }
    mCompleter->setCompletionPrefix(text.mid(1));
    mCompleter->popup()->setCurrentIndex(mCompleter->completionModel()->index(0, 0));
    mCompleter->complete(QRect(0, 0, width(), height()));
}

void ChatInput::fit()
{
    int rows = 0;
    for (QTextBlock block = document()->begin(); block.isValid() && rows < mostLines; block = block.next()) {
        blockBoundingRect(block); // Lays it out
        rows += qMax(1, block.lineCount());
    }
    setVerticalScrollBarPolicy(rows >= mostLines ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setFixedHeight(qBound(1, rows, mostLines) * fontMetrics().lineSpacing() + 6);
}

bool ChatInput::canInsertFromMimeData(const QMimeData *source) const
{
    return source->hasImage() || source->hasUrls() || QPlainTextEdit::canInsertFromMimeData(source);
}

void ChatInput::insertFromMimeData(const QMimeData *source)
{
    const QList<QUrl> urls = source->urls();
    const bool files = std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) { return url.isLocalFile(); });
    // Office programs also give a picture of the text
    if (files || (source->hasImage() && !source->hasText())) {
        emit pasted(source);
    } else {
        QPlainTextEdit::insertFromMimeData(source);
    }
}

void ChatInput::keyPressEvent(QKeyEvent *event)
{
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (mCompleter->popup()->isVisible() && (enter || event->key() == Qt::Key_Escape || event->key() == Qt::Key_Tab)) {
        event->ignore(); // For the list
    } else if (enter && !(event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier))) {
        emit sent();
    } else if (enter) {
        textCursor().insertBlock();
        ensureCursorVisible();
    } else if (event->key() == Qt::Key_Escape) {
        emit stopWanted();
    } else {
        QPlainTextEdit::keyPressEvent(event);
    }
}

void ChatInput::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    if (event->size().width() != event->oldSize().width()) {
        fit();
    }
}

void ChatInput::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        fit();
    }
}

// ---- The page ----

ChatPage::ChatPage(AgentChat *chat, QWidget *parent) : QWidget(parent), mChat(chat), mFolder(chat->folder())
{
    chat->setParent(this);
    setObjectName(u"chat"_s);
    setAttribute(Qt::WA_StyledBackground);
    setAcceptDrops(true);
    makeColumnOfEntries();
    makeInput();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mScroll, 1);
    layout->addLayout(mInputPlace);
    setFocusProxy(mInput);

    mChangedTimer.setSingleShot(true);
    mChangedTimer.setInterval(changedMs);
    connect(&mChangedTimer, &QTimer::timeout, this, &ChatPage::updateChanged);
    mWorkingTimer.setInterval(1000);
    connect(&mWorkingTimer, &QTimer::timeout, this, &ChatPage::updateWorking);
    constexpr int settledMs = 500;
    mSettled.setInterval(settledMs);
    mSettled.setSingleShot(true);
    connect(&mSettled, &QTimer::timeout, this, [this]() { mFromEnd = -1; });
    followChat();
    updateState();
    updateNotice();
}

void ChatPage::makeColumnOfEntries()
{
    mColumn = new QWidget;
    mColumn->setObjectName(u"chatColumn"_s);
    mOlder = new QPushButton(tr("Show Earlier"));
    mOlder->hide();
    mEntries = makeColumn(6);
    mQuestions = makeColumn(6);
    mWaiting = makeColumn(6);
    mNotice = makeColumn(6);
    auto *column = new QVBoxLayout(mColumn);
    column->setSpacing(6);
    column->addWidget(mOlder, 0, Qt::AlignHCenter);
    for (QBoxLayout *part : {mEntries, mQuestions, mWaiting, mNotice}) {
        column->addLayout(part);
    }
    column->addStretch();
    mScroll = new EntryArea;
    mScroll->setFrameShape(QFrame::NoFrame);
    mScroll->setWidgetResizable(true);
    mScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn); // Its place, as the text gets other lines when it comes and goes
    mScroll->setFocusPolicy(Qt::NoFocus);
    mScroll->setWidget(mColumn);
    QScrollBar *bar = mScroll->verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
        mAtEnd = value >= bar->maximum() - bar->singleStep();
        mFromEnd = mFromEnd >= 0 ? bar->maximum() - value : -1;
    });
    connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int, int most) {
        if (mAtEnd) {
            bar->setValue(most);
        } else if (mFromEnd >= 0) {
            bar->setValue(most - mFromEnd);
        }
    });
    connect(mOlder, &QPushButton::clicked, this, &ChatPage::showEarlier);
}

void ChatPage::makeInput()
{
    mPlan = new QToolButton;
    mPlan->setObjectName(u"chatPlan"_s);
    mPlan->setCheckable(true);
    mPlan->setIcon(symbolIcon(u"list"_s));
    mPlan->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mPlan->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    mPlan->setToolTip(tr("What it plans to do. Click to see all of it."));
    mPlan->hide();
    mTasks = plainLabel(QString(), "chatTasks");
    mTasks->hide();
    mAttached = new QWidget;
    mAttached->hide();
    new QHBoxLayout(mAttached);
    mAttached->layout()->setContentsMargins(0, 0, 0, 2);
    mInput = new ChatInput;
    mInput->setPlaceholderText(tr("Write to %1, or drop files here").arg(mChat->name()));
    mAttach = new QToolButton;
    mAttach->setIcon(symbolIcon(u"plus"_s));
    mAttach->setToolTip(tr("Add files or pictures. They can also be pasted or dropped here."));
    mAttach->setFocusPolicy(Qt::NoFocus);
    mOptions = new QHBoxLayout;
    mOptions->setSpacing(2);
    mWorking = new QLabel;
    mWorking->setObjectName(u"hint"_s);
    mContext = new QLabel;
    mContext->setObjectName(u"hint"_s);
    mContext->setToolTip(tr("How much of what it can keep in mind this conversation takes. It is shortened when it gets full."));
    mUsage = new QToolButton;
    mUsage->setObjectName(u"chatOption"_s);
    mUsage->setFocusPolicy(Qt::NoFocus);
    mUsage->setToolTip(tr("How much of your plan is used, from the limit that is closest.\nClick to see all limits and when they start again."));
    mUsage->hide();
    mStop = new QPushButton(tr("Stop"));
    mStop->setToolTip(tr("Stop what it does now (Esc)"));
    mStop->setFocusPolicy(Qt::NoFocus);
    mSend = new QPushButton(tr("Send"));
    mSend->setToolTip(tr("Send it (Enter). Shift+Enter makes a new line.\nWhile Claude works it is read after the step that runs."));
    mSend->setFocusPolicy(Qt::NoFocus);
    setStyleProperty(mSend, "primary", true);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    buttons->addWidget(mAttach);
    buttons->addLayout(mOptions);
    buttons->addStretch();
    buttons->addWidget(mStop);
    buttons->addWidget(mSend);
    mBox = new QFrame;
    mBox->setObjectName(u"chatBox"_s);
    auto *inside = new QVBoxLayout(mBox);
    inside->setContentsMargins(6, 4, 4, 4);
    inside->setSpacing(2);
    inside->addWidget(mAttached);
    inside->addWidget(mInput);
    inside->addLayout(buttons);
    mInputPlace = makeColumn(2);
    auto *status = new QHBoxLayout;
    status->setContentsMargins(6, 0, 6, 0);
    status->setSpacing(10);
    status->addWidget(mWorking);
    status->addWidget(mPlan, 1);
    status->addStretch();
    status->addWidget(mUsage);
    status->addWidget(mContext);
    mInputPlace->addLayout(status);
    mInputPlace->addWidget(mTasks);
    mInputPlace->addWidget(mBox);

    connect(mPlan, &QToolButton::toggled, mTasks, &QLabel::setVisible);
    connect(mAttach, &QToolButton::clicked, this, [this]() {
        const QPointer<ChatPage> self(this); // The chat can be closed in another window meanwhile
        const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add to the Message"), mChat->isCopy() ? QString() : mFolder);
        if (self) {
            attachFiles(files);
        }
    });
    connect(mInput, &ChatInput::sent, this, &ChatPage::sendDraft);
    connect(mInput, &ChatInput::pasted, this, &ChatPage::attach);
    connect(mInput, &ChatInput::stopWanted, mChat, &AgentChat::stop);
    connect(mInput, &ChatInput::textChanged, this, [this]() {
        updateState();
        emit changed();
    });
    connect(mSend, &QPushButton::clicked, this, &ChatPage::sendDraft);
    connect(mStop, &QPushButton::clicked, mChat, &AgentChat::stop);
    connect(mUsage, &QToolButton::clicked, this, &ChatPage::showUsage);
}

void ChatPage::followChat()
{
    connect(mChat, &AgentChat::stateChanged, this, [this]() {
        updateState();
        updateNotice();
        emit changed();
    });
    connect(mChat, &AgentChat::entryAdded, this, [this]() {
        addView(int(mChat->entries().size()) - 1);
        updateNotice();
    });
    connect(mChat, &AgentChat::entryChanged, this, [this](int index) {
        mChanged.insert(index);
        if (!mChangedTimer.isActive()) {
            mChangedTimer.start();
        }
    });
    connect(mChat, &AgentChat::replaced, this, [this]() {
        rebuild();
        updateNotice();
        updateOptions();
    });
    connect(mChat, &AgentChat::questionsChanged, this, &ChatPage::updateQuestions);
    connect(mChat, &AgentChat::commandsChanged, this, [this]() { mInput->setCommands(mChat->commands()); });
    connect(mChat, &AgentChat::optionsChanged, this, &ChatPage::updateOptions);
    connect(mChat, &AgentChat::planChanged, this, &ChatPage::updatePlan);
    connect(mChat, &AgentChat::waitingChanged, this, &ChatPage::updateWaiting);
    connect(mChat, &AgentChat::limitsChanged, this, &ChatPage::updateUsage);
    connect(mChat, &AgentChat::refused, this, [this](const ChatMessage &message, const QString &reason) {
        mDraft.pictures = message.pictures + mDraft.pictures;
        mDraft.files = message.files + mDraft.files;
        setDraft(message.text + (draft().isEmpty() ? QString() : u'\n' + draft()));
        updateAttached();
        if (!reason.isEmpty()) {
            tell(tr("Send"), reason);
        }
    });
}

void ChatPage::start()
{
    mChat->watch();
}

void ChatPage::setDraft(const QString &text)
{
    mInput->setPlainText(text);
    mInput->moveCursor(QTextCursor::End);
}

// ---- What is shown ----

void ChatPage::rebuild()
{
    clear(mEntries);
    mViews.clear();
    mChanged.clear();
    const int count = int(mChat->entries().size());
    mFirst = qMax(0, count - atOnce);
    mOlder->setVisible(mFirst > 0);
    mAtEnd = true;
    for (int i = mFirst; i < count; i++) {
        addView(i);
    }
    markAsking();
}

void ChatPage::markAsking()
{
    QStringList steps;
    for (const AgentChat::Question &question : mChat->questions()) {
        steps.append(question.step);
    }
    for (ChatEntryView *view : std::as_const(mViews)) {
        view->setAsking(steps);
    }
}

void ChatPage::addView(int index)
{
    auto *view = new ChatEntryView(mChat->entries()[index]);
    connect(view, &ChatEntryView::linkClicked, this, &ChatPage::linkClicked);
    connect(view, &ChatEntryView::fileWanted, this, &ChatPage::fileWanted);
    const int at = index - mFirst;
    mEntries->insertWidget(at, view);
    mViews.insert(at, view);
    if (mAtEnd && mViews.size() > mostShown) {
        const int gone = int(mViews.size()) - atOnce;
        for (int i = 0; i < gone; i++) {
            QWidget *first = mViews.takeFirst();
            mEntries->removeWidget(first);
            removeWidget(first);
        }
        mFirst += gone;
        mOlder->show();
    }
}

void ChatPage::showEarlier()
{
    QScrollBar *bar = mScroll->verticalScrollBar();
    mFromEnd = bar->maximum() - bar->value(); // Where the user is
    mAtEnd = false;
    const int until = mFirst;
    mFirst = qMax(0, mFirst - atOnce);
    for (int i = mFirst; i < until; i++) {
        addView(i);
    }
    mOlder->setVisible(mFirst > 0);
    markAsking();
    // The texts get their heights in several steps
    mSettled.start();
}

void ChatPage::updateChanged()
{
    const auto changed = mChanged;
    mChanged.clear();
    for (const int index : changed) {
        ChatEntryView *view = mViews.value(index - mFirst);
        if (view && index >= mFirst && index < mChat->entries().size()) {
            view->setEntry(mChat->entries()[index]);
        }
    }
}

void ChatPage::updateQuestions()
{
    // Those that are there stay as they are, as the user can have started with them
    const QList<AgentChat::Question> &questions = mChat->questions();
    for (int i = mQuestions->count() - 1; i >= 0; i--) {
        auto *widget = static_cast<ChatQuestion *>(mQuestions->itemAt(i)->widget());
        if (std::none_of(questions.cbegin(), questions.cend(), [&](const AgentChat::Question &question) { return question.id == widget->id(); })) {
            if (widget->isAncestorOf(QApplication::focusWidget())) {
                mInput->setFocus(); // To go on writing after the answer
            }
            mQuestions->removeWidget(widget);
            removeWidget(widget);
        }
    }
    for (int i = 0; i < questions.size(); i++) {
        const AgentChat::Question &question = questions[i];
        if (i < mQuestions->count() && static_cast<ChatQuestion *>(mQuestions->itemAt(i)->widget())->id() == question.id) {
            continue;
        }
        const QList<AgentChat::Entry> &entries = mChat->entries();
        const auto step = std::find_if(entries.crbegin(), entries.crend(), [&](const AgentChat::Entry &entry) {
            return entry.kind == AgentChat::Entry::Step && entry.id == question.step;
        });
        auto *widget = new ChatQuestion(question, step == entries.crend() ? nullptr : &*step, mChat->name());
        const QJsonValue id = question.id;
        connect(widget, &ChatQuestion::chosen, mChat, [this, id](const QString &choice) { mChat->answer(id, choice); });
        connect(widget, &ChatQuestion::filled, mChat, [this, id](const QJsonObject &fields) { mChat->answer(id, fields); });
        connect(widget, &ChatQuestion::skipped, mChat, [this, id]() { mChat->skip(id); });
        mQuestions->insertWidget(i, widget);
        mAtEnd = true;
    }
    markAsking();
    updateState();
    emit changed();
}

void ChatPage::updateWaiting()
{
    clear(mWaiting);
    for (const ChatMessage &message : mChat->waiting()) {
        auto *unread = new QFrame;
        unread->setObjectName(u"chatUnread"_s);
        auto *column = new QVBoxLayout(unread);
        column->setContentsMargins(10, 5, 10, 5);
        column->setSpacing(0);
        column->addWidget(plainLabel(tr("Not read yet"), "hint"));
        column->addWidget(plainLabel(message.text.isEmpty() ? tr("Pictures or files") : message.text));
        mWaiting->addWidget(unread);
    }
}

void ChatPage::updatePlan()
{
    const QList<AgentChat::Task> &plan = mChat->plan();
    QStringList lines;
    int done = 0;
    QString now;
    for (const AgentChat::Task &task : plan) {
        const bool isDone = task.status == "completed"_L1, isNow = task.status == "in_progress"_L1;
        done += isDone;
        if (isNow && now.isEmpty()) {
            now = task.text;
        }
        lines.append((isDone ? u"✓  "_s : isNow ? u"●  "_s : u"○  "_s) + task.text);
    }
    mPlan->setText(tr("%1 of %2 done").arg(done).arg(plan.size()) + buttonText(now.isEmpty() ? QString() : u" · "_s + now));
    mTasks->setText(lines.join(u'\n'));
    const bool isShown = !plan.isEmpty() && done < plan.size();
    mPlan->setVisible(isShown);
    mTasks->setVisible(isShown && mPlan->isChecked());
}

void ChatPage::updateState()
{
    const AgentChat::State state = mChat->state();
    const bool isWorking = state == AgentChat::Working;
    if (isWorking && !mWorkingTimer.isActive()) {
        mWorkingTimer.start();
    } else if (!isWorking) {
        mWorkingTimer.stop();
    }
    updateWorking();
    mStop->setVisible(isWorking);
    ChatMessage message = mDraft;
    message.text = mInput->toPlainText();
    mSend->setEnabled(!message.isEmpty() && (state == AgentChat::Idle || isWorking));
    mContext->setVisible(mChat->contextUsed() >= 0.01);
    mContext->setText(tr("%1 % full").arg(qRound(mChat->contextUsed() * 100)));
    updateUsage(); // A limit can have started again
}

void ChatPage::updateUsage()
{
    double most = 0;
    for (const AgentChat::Limit &limit : currentLimits(*mChat)) {
        most = qMax(most, limit.percent);
    }
    const bool hasLimits = !mChat->limits().isEmpty();
    mUsage->setVisible(hasLimits || mChat->billing().canCost());
    mUsage->setText(hasLimits ? tr("Usage %1 %").arg(qRound(most)) : tr("Paid for each use"));
}

void ChatPage::showUsage()
{
    auto *panel = new UsagePanel(mChat, window());
    const QSize size = panel->sizeHint();
    panel->popup(mUsage->mapToGlobal(QPoint(mUsage->width() - size.width(), -size.height() - 4)));
    mChat->askLimits();
}

void ChatPage::updateWorking()
{
    const bool isWorking = isBusy();
    mWorking->setVisible(isWorking);
    if (isWorking) {
        const qint64 seconds = mChat->workedMs() / 1000;
        mWorking->setText(mChat->isAsking() ? tr("Waits for your answer")
                          : seconds < 60 ? tr("Working, %1 s").arg(seconds) : tr("Working, %1 min").arg(seconds / 60));
    }
}

// What to do when there is no conversation yet, or it can not go on
void ChatPage::updateNotice()
{
    const AgentChat::State state = mChat->state();
    QString reason = u"%1 %2 %3 %4"_s.arg(state).arg(mChat->entries().isEmpty()).arg(mChat->deletable().join(u' '), mChat->problem()) + mChat->billing().paidLogin;
    for (const AgentChat::Earlier &one : mChat->earlier()) {
        reason += u' ' + one.id;
    }
    if (reason == mNoticeFor) {
        return; // The buttons stay
    }
    mNoticeFor = reason;
    clear(mNotice);
    auto *buttons = new ButtonRow;
    const auto addButton = [&](const QString &text, const QString &toolTip, auto function) {
        auto *button = new QPushButton(text);
        button->setAutoDefault(false);
        button->setToolTip(toolTip);
        connect(button, &QPushButton::clicked, this, function);
        buttons->add(button);
    };
    const auto tryAgain = [this]() { mChat->start(); };
    const QString name = mChat->name();
    if (state == AgentChat::Starting || state == AgentChat::Stopped) {
        mNotice->addWidget(plainLabel(tr("Starting %1…").arg(name), "hint"));
    } else if (state == AgentChat::Missing) {
        const tools::Agent agent = tools::agent(mChat->agent());
        const QString page = tools::tool(agent.chatTool).page;
        mNotice->addWidget(plainLabel(tr("The chat needs a program that is not installed: %1").arg(agent.adapter), "chatAsks"));
        mNotice->addWidget(plainLabel(tr("It connects %1 with this window. Install shows you the command for it in a terminal, and the chat starts when that is done. "
                                         "In a terminal %1 works without it.").arg(name), "hint"));
        addButton(tr("Install…"), tr("Writes the command in a terminal. It runs when you press Enter there."),
                  [this, agent]() { emit terminalWanted(tools::installTask(agent.chatTool)); });
        addButton(tr("Its Page"), plainTip(page), [page]() { QDesktopServices::openUrl(QUrl(page)); });
        addButton(tr("Use a Terminal"), tr("Start %1 in a terminal instead").arg(name), [this]() { emit terminalWanted(mChat->agent()); });
        addButton(tr("Try Again"), {}, tryAgain);
    } else if (state == AgentChat::LoggedOut) {
        mNotice->addWidget(plainLabel(tr("%1 is not logged in").arg(name), "chatAsks"));
        mNotice->addWidget(plainLabel(tr("Log In opens a terminal where %1 does that. It opens a page in the browser, or shows its address, which you can open on any "
                                         "computer. When the page gives you a code, paste that in the terminal. The chat goes on when it is done.").arg(name), "hint"));
        addButton(tr("Log In…"), {}, [this]() { emit terminalWanted(tools::loginTask(mChat->agent())); });
        addButton(tr("Try Again"), tr("When you logged in somewhere else"), tryAgain);
    } else if (state == AgentChat::CanCost) {
        const QString login = mChat->billing().paidLogin;
        if (login.isEmpty()) {
            mNotice->addWidget(plainLabel(tr("Extra usage is on, which can cost more than your plan"), "chatAsks"));
            mNotice->addWidget(plainLabel(tr("When you reach a limit of the plan %1 does not stop, but goes on at the prices of the API. You can turn that off or set a limit "
                                             "for it on the page with your settings.").arg(name), "hint"));
        } else {
            mNotice->addWidget(plainLabel(tr("%1 is not logged in with a known plan here, so each message can cost money").arg(name), "chatAsks"));
            mNotice->addWidget(plainLabel(tr("It is logged in with: %1").arg(login), "hint"));
            mNotice->addWidget(plainLabel(tr("To use your plan, remove that login where it is set, such as in the settings of your shell, of %1 or of this folder, and start VESC Desk again.")
                                          .arg(name), "hint"));
        }
        addButton(tr("Use It Anyway"), tr("Nothing is sent before you press this. It is for all chats on\nthis computer, until VESC Desk is started again or this changes."),
                  [this, login]() { mChat->accept(login); });
        if (login.isEmpty()) {
            const QString page = u"https://claude.ai/settings/usage"_s;
            addButton(tr("Settings…"), plainTip(page), [page]() { QDesktopServices::openUrl(QUrl(page)); });
            addButton(tr("Check Again"), tr("When you turned it off"), [this]() { mChat->askLimits(); });
        }
    } else if (state == AgentChat::Failed) {
        mNotice->addWidget(plainLabel(mChat->problem(), "chatFailed"));
        addButton(tr("Try Again"), tr("Start it again and go on with this conversation"), tryAgain);
        addButton(tr("New Conversation"), {}, [this]() { mChat->open(QString()); });
    } else if (mChat->entries().isEmpty()) {
        mNotice->addWidget(plainLabel(tr("%1 in %2").arg(name, QFileInfo(mFolder).fileName()), "startTitle"));
        const QList<AgentChat::Earlier> &earlier = mChat->earlier();
        mNotice->addWidget(plainLabel(earlier.isEmpty() ? tr("Write below what you want. What it changes is shown in this window while it works.")
                                      : tr("Write below what you want, or go on with an earlier conversation in this folder:"), "hint"));
        constexpr int most = 8;
        for (const AgentChat::Earlier &one : earlier.first(qMin(earlier.size(), most))) {
            auto *button = new QToolButton;
            button->setObjectName(u"chatEarlier"_s);
            button->setText(buttonText(shortTime(one.time) + u"   "_s + one.title));
            button->setToolTip(tr("Go on with it here. End it first where it is open now, such as in a terminal."));
            connect(button, &QToolButton::clicked, this, [this, id = one.id]() { mChat->open(id); });
            auto *row = new QWidget;
            auto *parts = new QHBoxLayout(row);
            parts->setContentsMargins(0, 0, 0, 0);
            parts->setSpacing(2);
            if (!mChat->deletable().isEmpty()) {
                auto *remove = new QToolButton;
                const bool canDelete = mChat->deletable().contains(one.id);
                remove->setIcon(symbolIcon(u"close"_s));
                remove->setEnabled(canDelete);
                remove->setToolTip(canDelete ? tr("Delete this conversation")
                                   : tr("It can not be deleted here, as it is still open\nor from the desktop app of %1").arg(name));
                connect(remove, &QToolButton::clicked, this, [this, one]() {
                    deleteEarlier({one.id}, tr("Delete this conversation from %1?\n\n%2").arg(shortTime(one.time), one.title));
                });
                parts->addWidget(remove);
            }
            parts->addWidget(button);
            parts->addStretch();
            mNotice->addWidget(row);
        }
        if (mChat->deletable().size() > 1) {
            addButton(tr("Delete All %1…").arg(mChat->deletable().size()),
                      tr("Deletes the earlier conversations in this folder, also the older\nones that are not in the list. Those that are still open or from\n"
                         "the desktop app of %1 are kept.").arg(name), [this]() {
                const QStringList all = mChat->deletable();
                deleteEarlier(all, tr("Delete all %1 earlier conversations in %2?").arg(all.size()).arg(QFileInfo(mFolder).fileName()));
            });
        }
    }
    if (buttons->isEmpty()) {
        delete buttons;
    } else {
        mNotice->addWidget(buttons);
    }
}

void ChatPage::deleteEarlier(const QStringList &sessions, const QString &question)
{
    if (confirm(this, tr("Delete"), question + u"\n\n"_s + tr("This can not be undone, and also counts for %1 in a terminal.").arg(mChat->name()))) {
        mChat->deleteEarlier(sessions);
    }
}

// ---- What can be chosen ----

void ChatPage::updateOptions()
{
    clear(mOptions);
    for (const QString &category : {u"mode"_s, u"model"_s, u"thought_level"_s}) { // The others are rarely needed
        for (const AgentChat::Option &option : mChat->options()) {
            const auto choice = std::find_if(option.choices.cbegin(), option.choices.cend(), [&](const AgentChat::Choice &one) { return one.value == option.value; });
            if (option.category != category || choice == option.choices.cend()) {
                continue;
            }
            auto *button = new QToolButton;
            button->setObjectName(u"chatOption"_s);
            button->setFocusPolicy(Qt::NoFocus);
            // The normal model has its name in the description
            const QString name = category == "model"_L1 && choice->value == "default"_L1 && !choice->about.isEmpty() ? choice->about : choice->name;
            const QString shown = category == "thought_level"_L1 ? option.name + u": "_s + name : name;
            constexpr int most = 22; // It can be at the side, where there is little room
            button->setText(buttonText(shown.size() > most ? shown.left(most) + u"…"_s : shown));
            button->setToolTip(plainTip(option.name + (choice->about.isEmpty() ? QString() : u": "_s + choice->about)));
            connect(button, &QToolButton::clicked, this, [this, id = option.id, button]() { showOptions(id, button); });
            mOptions->addWidget(button);
        }
    }
}

void ChatPage::showOptions(const QString &id, QToolButton *button)
{
    const QList<AgentChat::Option> &options = mChat->options();
    const auto option = std::find_if(options.cbegin(), options.cend(), [&](const AgentChat::Option &one) { return one.id == id; });
    if (option == options.cend()) {
        return;
    }
    auto *menu = makeMenu(this);
    addMenuTitle(menu, option->name, plainTip(option->about));
    auto *group = new QActionGroup(menu);
    for (const AgentChat::Choice &choice : option->choices) {
        QAction *action = addMenuChoice(group, buttonText(choice.name), choice.value == option->value);
        action->setToolTip(plainTip(choice.about));
        connect(action, &QAction::triggered, this, [this, id, value = choice.value]() { mChat->setOption(id, value); });
        menu->addAction(action);
    }
    menu->popup(button->mapToGlobal(QPoint(0, -menu->sizeHint().height())));
}

// ---- What the user sends ----

void ChatPage::sendDraft()
{
    ChatMessage message = mDraft;
    message.text = mInput->toPlainText();
    if (message.isEmpty() || !mSend->isEnabled()) {
        return;
    }
    mDraft = {};
    mInput->clear();
    updateAttached();
    mAtEnd = true;
    mChat->send(message);
}

bool ChatPage::send(const QString &text)
{
    if (mChat->state() != AgentChat::Idle && mChat->state() != AgentChat::Working) {
        return false;
    }
    mAtEnd = true;
    mChat->send({text});
    return true;
}

void ChatPage::attach(const QMimeData *data)
{
    QStringList files;
    const QList<QUrl> urls = data->urls();
    for (const QUrl &url : urls) {
        if (url.isLocalFile()) {
            files.append(url.toLocalFile());
        }
    }
    if (!files.isEmpty()) {
        attachFiles(files);
    } else {
        const QImage image = qvariant_cast<QImage>(data->imageData());
        if (image.isNull()) {
            mInput->insertPlainText(data->text());
        } else {
            mDraft.pictures.append({image});
            updateAttached();
        }
    }
    mInput->setFocus();
}

void ChatPage::attachFiles(const QStringList &files)
{
    for (const QString &file : files) {
        const QImage image = mChat->takesPictures() && canBeSent(file) ? QImage(file) : QImage();
        if (image.isNull() && !mayAttach(file)) {
            break;
        } else if (image.isNull()) {
            mDraft.files.append(QDir::cleanPath(file));
        } else {
            mDraft.pictures.append({image, file});
        }
    }
    updateAttached();
    mInput->setFocus();
}

// They are copied to the other computer, as the agent can not read them here
bool ChatPage::mayAttach(const QString &file)
{
    if (!mChat->isCopy()) {
        return true;
    }
    qint64 bytes = QFileInfo(file).size();
    for (const QString &other : std::as_const(mDraft.files)) {
        bytes += QFileInfo(other).size();
    }
    const bool isFile = QFileInfo(file).isFile();
    if (!isFile || bytes > RemoteChat::mostBytes) {
        tell(tr("Add to the Message"),
             isFile ? tr("The files are too large to be copied to the other computer. All of them can have %1.").arg(QLocale().formattedDataSize(RemoteChat::mostBytes, 0))
                    : tr("Folders can not be copied to the other computer. Add the files in it, or write where it is there."));
        return false;
    }
    return true;
}

// Not at once, as the chat can be closed in another window while it is shown, and the one who called goes on after this
void ChatPage::tell(const QString &title, const QString &text)
{
    QTimer::singleShot(0, this, [this, title, text]() { showMessage(this, QMessageBox::Information, title, text); });
}

void ChatPage::updateAttached()
{
    auto *layout = static_cast<QBoxLayout *>(mAttached->layout());
    clear(layout);
    const auto add = [&](QLabel *label, const QString &toolTip, auto remove) {
        auto *chip = new QFrame;
        chip->setObjectName(u"chatChip"_s);
        chip->setToolTip(plainTip(toolTip));
        auto *row = new QHBoxLayout(chip);
        row->setContentsMargins(6, 2, 2, 2);
        row->setSpacing(2);
        auto *button = new QToolButton;
        button->setIcon(symbolIcon(u"close"_s));
        button->setToolTip(tr("Remove it from the message"));
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QToolButton::clicked, this, [this, remove]() {
            remove();
            updateAttached();
        });
        row->addWidget(label);
        row->addWidget(button, 0, Qt::AlignTop);
        layout->addWidget(chip);
    };
    constexpr int height = 48;
    for (qsizetype i = 0; i < mDraft.pictures.size(); i++) {
        const ChatMessage::Picture &picture = mDraft.pictures[i];
        QLabel *label = makePicture({picture.image.scaledToHeight(qMin(height, picture.image.height()), Qt::SmoothTransformation), picture.image.size()});
        label->setToolTip(QString());
        add(label, picture.path.isEmpty() ? tr("A picture from the clipboard") : QDir::toNativeSeparators(picture.path),
            [this, i]() { mDraft.pictures.removeAt(i); });
    }
    for (qsizetype i = 0; i < mDraft.files.size(); i++) {
        const QString &file = mDraft.files[i];
        auto *label = new QLabel(visibleText(QFileInfo(file).fileName()));
        label->setTextFormat(Qt::PlainText);
        add(label, (mChat->isCopy() ? tr("It is copied to the other computer, where %1 reads it: %2") : tr("%1 reads it itself: %2")).arg(mChat->name(), visibleText(QDir::toNativeSeparators(file))), [this, i]() { mDraft.files.removeAt(i); });
    }
    layout->addStretch();
    mAttached->setVisible(!mDraft.pictures.isEmpty() || !mDraft.files.isEmpty());
    updateState();
}

void ChatPage::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() || event->mimeData()->hasImage() || event->mimeData()->hasText()) {
        event->setDropAction(event->possibleActions() & Qt::CopyAction ? Qt::CopyAction : Qt::LinkAction); // Never move what is dropped
        event->accept();
        setStyleProperty(mBox, "dropping", true); // It goes there, also when it is dropped above it
    }
}

void ChatPage::dragLeaveEvent(QDragLeaveEvent *)
{
    setStyleProperty(mBox, "dropping", false);
}

void ChatPage::dropEvent(QDropEvent *event)
{
    setStyleProperty(mBox, "dropping", false);
    event->setDropAction(event->possibleActions() & Qt::CopyAction ? Qt::CopyAction : Qt::LinkAction);
    event->accept();
    attach(event->mimeData());
}

// ---- The look ----

void ChatPage::placeColumn()
{
    const int side = qMax(8, (width() - qRound(widest * textZoom())) / 2);
    mColumn->layout()->setContentsMargins(side, 8, qMax(0, side - mScroll->verticalScrollBar()->sizeHint().width()), 8);
    mInputPlace->setContentsMargins(side - 1, 0, side - 1, 6);
}

void ChatPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    placeColumn();
}

void ChatPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (mIsOld) {
        const bool isGone = mAtEnd;
        if (isGone) {
            rebuild();
        }
        updateLook(!isGone);
    }
}

void ChatPage::showAgain()
{
    mIsOld = !isVisible();
    if (mIsOld) { // Not until it is shown, as there can be many chats and long ones
        if (mAtEnd) { // It would be made like this again. Each new size takes time for all that is there, also when it is hidden.
            clear(mEntries);
            mViews.clear();
            mChanged.clear();
            mFirst = int(mChat->entries().size());
        }
    } else {
        updateLook(true);
    }
}

void ChatPage::updateLook(bool withEntries)
{
    mIsOld = false;
    mAttach->setIcon(symbolIcon(u"plus"_s));
    mPlan->setIcon(symbolIcon(u"list"_s));
    placeColumn();
    mInput->fit();
    for (ChatEntryView *view : std::as_const(mViews)) {
        if (withEntries) {
            view->showAgain();
        }
    }
    for (int i = 0; i < mQuestions->count(); i++) {
        for (ChatText *text : mQuestions->itemAt(i)->widget()->findChildren<ChatText *>()) {
            text->showAgain();
        }
    }
    updateAttached();
}
