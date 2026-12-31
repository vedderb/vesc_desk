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

#include "toolsdialog.h"
#include "dialogs.h"
#include "theme.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QThreadPool>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>
#include <memory>

using namespace Qt::StringLiterals;

constexpr int againMs = 3000;

static QLabel *makeText(const QString &text, const QString &name = {})
{
    auto *label = new QLabel(text);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    return label;
}

namespace {
// Long ones have no spaces where a line could end
class CommandText : public QTextEdit
{
public:
    explicit CommandText(const QString &command)
    {
        setObjectName(u"toolCommand"_s);
        setReadOnly(true);
        setPlainText(command);
        setFrameShape(QFrame::NoFrame);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTabChangesFocus(true);
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred); // Fixed would keep the height of the first width
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    int heightForWidth(int width) const override
    {
        const std::unique_ptr<QTextDocument> text(document()->clone());
        text->setTextWidth(width - contentsMargins().left() - contentsMargins().right());
        return qCeil(text->size().height()) + contentsMargins().top() + contentsMargins().bottom();
    }
    QSize sizeHint() const override { return {200, heightForWidth(qMax(200, width()))}; }
    QSize minimumSizeHint() const override { return {200, fontMetrics().lineSpacing()}; }
};
} // namespace

ToolsDialog::ToolsDialog(QWidget *parent, const std::function<void(const QString &task)> &run) : QDialog(parent), mRun(run)
{
    setWindowTitle(tr("Install and Log In"));
    auto *text = makeText(tr("%1 needs git, and the others only for what is beside them. When you open another computer, the programs there are used, and "
                             "%1 has this list there too.").arg(QStringLiteral(APP_NAME)), u"hint"_s);
    text->setWordWrap(true);
    mRows = new QVBoxLayout;
    mRows->setSpacing(10);
    mRows->addWidget(makeText(tr("Looking for them…"), u"hint"_s));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *content = new QWidget;
    auto *inside = new QVBoxLayout(content);
    inside->setContentsMargins(0, 0, 0, 0);
    inside->setSpacing(12);
    inside->addWidget(text);
    inside->addLayout(mRows);
    inside->addStretch(1);
    mScroll = new QScrollArea; // With a large text and much that is missing it can be higher than the screen
    mScroll->setFrameShape(QFrame::NoFrame);
    mScroll->setWidgetResizable(true);
    mScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mScroll->setFocusPolicy(Qt::NoFocus);
    mScroll->setWidget(content);
    content->setAutoFillBackground(false); // As the dialog, and not as a list
    mScroll->viewport()->setAutoFillBackground(false);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    layout->addWidget(mScroll);
    layout->addWidget(buttons);
    setMinimumWidth(fontMetrics().averageCharWidth() * 100);

    connect(&mTimer, &QTimer::timeout, this, &ToolsDialog::readAgain);
    mTimer.start(againMs);
    readAgain();
}

// The chat has a Claude Code with it, which can be the only one
static tools::Id loginOf(const ToolsDialog::State &state)
{
    const auto isHere = [&](tools::Id wanted) {
        return std::any_of(state.tools.cbegin(), state.tools.cend(), [&](const auto &one) { return one.first == wanted && !one.second.file.isEmpty(); });
    };
    return isHere(tools::Claude) ? tools::Claude : isHere(tools::ClaudeChat) ? tools::ClaudeChat : tools::Git;
}

ToolsDialog::State ToolsDialog::read(State state)
{
    if (state.tools.isEmpty()) {
        for (const tools::Id id : tools::used()) {
            state.tools.append(std::pair(id, tools::Tool()));
        }
    }
    for (auto &[id, tool] : state.tools) {
        if (tool.file.isEmpty()) {
            tool = tools::tool(id);
        }
        if (id != tools::Git && id == loginOf(state) && !state.isLoggedIn) {
            state.isLoggedIn = tools::isClaudeLoggedIn(id, tool.file);
        }
    }
    return state;
}

void ToolsDialog::readAgain()
{
    if (mIsReading) {
        return;
    }
    mIsReading = true;
    QThreadPool::globalInstance()->start([guard = QPointer(this), before = mState]() {
        const State state = read(before);
        QMetaObject::invokeMethod(qApp, [guard, state]() {
            if (guard) {
                guard->mIsReading = false;
                guard->showState(state);
            }
        });
    });
}

void ToolsDialog::showState(const State &state)
{
    const auto files = [](const State &one) {
        QStringList list;
        for (const auto &[id, tool] : one.tools) {
            list.append(tool.file);
        }
        return list;
    };
    if (!mState.tools.isEmpty() && files(state) == files(mState) && state.isLoggedIn == mState.isLoggedIn) {
        return; // The buttons stay
    }
    mState = state;
    while (QLayoutItem *item = mRows->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    for (const auto &[id, tool] : state.tools) {
        QWidget *row = makeRow(id, tool);
        mRows->addWidget(row);
        row->show(); // Its height is only known then. Qt would do it later.
    }
    if (isVisible()) {
        fit();
    }
}

void ToolsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    fit();
}

// As high as all of the list, when the screen is
void ToolsDialog::fit()
{
    layout()->activate();
    const QRect room = screen()->availableGeometry();
    const int missing = mScroll->widget()->heightForWidth(mScroll->viewport()->width()) - mScroll->viewport()->height();
    resize(width(), qMin(height() + missing, room.height() * 9 / 10));
    const int below = frameGeometry().bottom() - room.bottom();
    if (below > 0) {
        move(x(), qMax(room.top(), y() - below));
    }
}

QWidget *ToolsDialog::makeRow(tools::Id id, const tools::Tool &tool)
{
    auto *row = new QWidget;
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    const bool isHere = !tool.file.isEmpty();
    const bool needsLogin = id != tools::Git && id == loginOf(mState) && !mState.isLoggedIn;
    auto *line = new QHBoxLayout;
    line->setSpacing(8);
    line->addWidget(makeText(tool.name, u"toolName"_s));
    line->addWidget(makeText(tool.use, u"hint"_s), 1);
    QLabel *state = makeText(needsLogin ? tr("Not logged in") : isHere ? tr("✓ Installed") : tr("Not installed"), isHere && !needsLogin ? u"hint"_s : u"toolMissing"_s);
    state->setToolTip(plainTip(tool.file));
    line->addWidget(state);
    layout->addLayout(line);

    auto *buttons = new QHBoxLayout;
    const auto addButton = [&](const QString &text, const QString &toolTip) {
        auto *button = new QPushButton(text);
        button->setAutoDefault(false);
        button->setToolTip(toolTip);
        buttons->addWidget(button);
        return button;
    };
    const auto addCommand = [&](const QString &command, const QString &task, const QString &terminalText, const QString &terminalTip) {
        layout->addWidget(new CommandText(command));
        QPushButton *copy = addButton(tr("Copy"), tr("To paste it in a terminal"));
        connect(copy, &QPushButton::clicked, copy, [copy, command]() {
            QGuiApplication::clipboard()->setText(command);
            copy->setText(tr("Copied"));
        });
        if (mRun) {
            connect(addButton(terminalText, terminalTip), &QPushButton::clicked, this, [this, task]() { run(task); });
        }
    };
    if (needsLogin) {
        addCommand(tools::task(tools::loginTask(u"claude"_s)).command, tools::loginTask(u"claude"_s), tr("Log In"),
                   tr("In a terminal. It opens a page in the browser, or shows its address, which you can open on any computer."));
    } else if (!isHere) {
        if (!tool.install.isEmpty()) {
            addCommand(tool.install, tools::installTask(id), tr("In a Terminal"), tr("Writes it in a terminal. It runs when you press Enter there."));
        }
        connect(addButton(tr("Its Page"), plainTip(tool.page)), &QPushButton::clicked, this, [page = tool.page]() { QDesktopServices::openUrl(QUrl(page)); });
    }
    if (buttons->count() > 0) {
        QLabel *note = makeText(isHere ? QString() : tool.note, u"hint"_s);
        buttons->addSpacing(5);
        buttons->addWidget(note, 1);
        layout->addLayout(buttons);
    } else {
        delete buttons;
    }
    return row;
}

void ToolsDialog::run(const QString &task)
{
    accept();
    mRun(task);
}
