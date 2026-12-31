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

#include "startpage.h"
#include "actionlog.h"
#include "agentclient.h"
#include "computers.h"
#include "dialogs.h"
#include "menus.h"
#include "placelabel.h"
#include "repomodel.h"
#include "theme.h"
#include <QEvent>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStandardPaths>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QWheelEvent>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxWidth = 760;

// One line as in the other lists: what it is, where, and at the right how many repositories and when it changed
class SetDelegate : public QStyledItemDelegate
{
public:
    explicit SetDelegate(const QList<RepoSetFile> *sets, QObject *parent) : QStyledItemDelegate(parent), mSets(sets) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return {200, option.fontMetrics.height() + 11};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.row() >= mSets->size()) {
            return;
        }
        const RepoSetFile &set = (*mSets)[index.row()];
        const Colors &c = colors();
        const bool hovered = option.state & QStyle::State_MouseOver;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(hovered ? c.accentDim : c.card);
        painter->drawRoundedRect(option.rect.adjusted(0, 0, 0, -3), 6, 6);

        QRect rect = option.rect.adjusted(10, 0, -10, -3);
        const int space = 2 * option.fontMetrics.horizontalAdvance(u' ');
        auto draw = [&](const QFont &font, const QColor &color, const QString &text, Qt::AlignmentFlag side) {
            painter->setFont(font);
            painter->setPen(color);
            const QString shown = QFontMetrics(font).elidedText(text, Qt::ElideMiddle, rect.width());
            painter->drawText(rect, side | Qt::AlignVCenter, shown);
            const int width = QFontMetrics(font).horizontalAdvance(shown) + space;
            if (side == Qt::AlignLeft) {
                rect.setLeft(rect.left() + width);
            } else {
                rect.setRight(rect.right() - width);
            }
        };
        draw(option.font, c.muted, (set.repos == 1 ? QObject::tr("1 repository") : QObject::tr("%1 repositories").arg(set.repos))
             + u"  "_s + ageText(set.changed), Qt::AlignRight);
        QFont bold = option.font;
        bold.setWeight(QFont::Medium);
        draw(bold, c.title, set.title, Qt::AlignLeft);
        draw(option.font, c.muted, shortPath(set.where), Qt::AlignLeft);
        painter->restore();
    }

private:
    const QList<RepoSetFile> *mSets;
};
}

namespace {

constexpr int longestComputer = 170;

// Filled where VESC Desk is open, a ring where the computer is on, and gray when it does not answer
QIcon stateIcon(int state)
{
    constexpr int size = 16, scale = 2;
    QPixmap pixmap(size * scale, size * scale);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool answers = state == Computers::Open || state == Computers::On;
    painter.setPen(QPen(answers ? colors().added : colors().disabled, 1.5));
    painter.setBrush(state == Computers::Open ? QBrush(colors().added) : QBrush(Qt::NoBrush));
    painter.drawEllipse(QRectF(4, 4, 8, 8));
    return pixmap;
}

} // namespace

StartPage::StartPage(QWidget *parent) : QWidget(parent), mFolder(QDir::currentPath()), mCancel(std::make_shared<std::atomic_bool>(false))
{
    setObjectName(u"page"_s);
    setAttribute(Qt::WA_StyledBackground);
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);

    auto *title = new QLabel(tr("Which repositories do you want to watch?"));
    title->setObjectName(u"startTitle"_s);
    auto *ways = new QGridLayout;
    ways->setHorizontalSpacing(10);
    ways->setVerticalSpacing(6);
    ways->setColumnStretch(1, 1);
    auto addWay = [ways](const QString &name, const QString &hint, const QString &tip) {
        auto *button = new QPushButton(name);
        button->setToolTip(tip);
        auto *text = new QLabel(hint);
        text->setObjectName(u"hint"_s);
        text->setWordWrap(true);
        const int row = ways->rowCount();
        ways->addWidget(button, row, 0, Qt::AlignTop);
        ways->addWidget(text, row, 1);
        return button;
    };
    auto *add = addWay(tr("Add Folder…"), tr("Start here with one git repository, or a folder with several. You can also drop it on this "
                                             "window."), tr("Shows what changes in it as it happens. Nothing in it is changed."));
    add->setProperty("primary", true);
    auto *folder = addWay(tr("Open Working Folder…"), tr("The folder with your projects. Repository sets in it are listed below."),
                          tr("Looks for them in this folder and three levels down"));
    auto *open = addWay(tr("Open File…"), tr("A Markdown page to read or edit, a repository set (.md) or a tab that you saved (.vesc_desk)."),
                        tr("Opens in its own tab"));
#ifdef HAS_TERMINAL
    auto *computer = addWay(tr("Another Computer…"), tr("Go on with what is open in VESC Desk on another computer, over SSH."),
                            tr("What runs in them runs there, and goes on when you leave"));
    connect(computer, &QPushButton::clicked, this, &StartPage::computerWanted);
#endif
    const bool hasGit = !QStandardPaths::findExecutable(u"git"_s).isEmpty();
    auto *tools = addWay(tr("Install and Log In…"), hasGit ? tr("Claude, SSH and other programs that this one can use, and which of them are here already.")
                                                           : tr("git is not installed, and without it no changes can be shown. The command for it is here."),
                         tr("With the commands to install them and to log in"));
    connect(tools, &QPushButton::clicked, this, &StartPage::toolsWanted);
    auto *sets = new QLabel(tr("Recent and nearby"));
    sets->setObjectName(u"startTitle"_s);
    mText = new QLabel;
    mText->setObjectName(u"hint"_s);
    mText->setTextFormat(Qt::PlainText);
    mText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    mText->setWordWrap(true);
    mList = new QListWidget;
    mList->setObjectName(u"sets"_s);
    mList->setItemDelegate(new SetDelegate(&mSets, mList));
    mList->setMouseTracking(true);
    mList->setCursor(Qt::PointingHandCursor);
    mList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    mOthers = new QCheckBox(tr("Other computers"));
    mOthersHint = new QLabel;
    mOthersHint->setObjectName(u"hint"_s);
    mOthersHint->setTextFormat(Qt::PlainText);
    mOthersHint->setWordWrap(true);
    for (QWidget *widget : {static_cast<QWidget *>(mOthers), static_cast<QWidget *>(mOthersHint)}) {
        widget->setToolTip(tr("VESC Desk on another computer can show what is open on this one and work in it, also type in the terminals. "
                              "Only who can log in here with SSH can do that.\n\nThis is for a network that you trust, such as the one at home. "
                              "Do not open SSH to the internet for it: use a VPN."));
        widget->hide();
    }
    mAnnounce = new QPushButton(tr("Show in Network"));
    mAnnounce->setCheckable(true);
    mAnnounce->setToolTip(tr("VESC Desk on other computers in the same network lists this one, so that you do not have to write its address.\n\n"
                             "It sends the names of this computer and of your user to all in the network, so leave it off in a public one. "
                             "It is off again when VESC Desk is closed."));
    mAnnounce->hide();
    connect(mOthers, &QCheckBox::toggled, this, &StartPage::othersAllowed);
    connect(mAnnounce, &QPushButton::toggled, this, &StartPage::announceWanted);
    auto makeRow = [](const QString &text) {
        ComputerRow row{new QLabel(text), new QHBoxLayout};
        row.title->hide();
        row.buttons->setSpacing(6);
        row.buttons->addStretch();
        return row;
    };
    mKnown = makeRow(tr("Used before"));
    mNearby = makeRow(tr("In this network"));

    mLog = new QCheckBox(tr("Keep a log"));
    mLog->setChecked(ActionLog::isEnabled());
    auto *logHint = new QLabel(tr("What you search for and open. It stays on this computer."));
    logHint->setObjectName(u"hint"_s);
    logHint->setWordWrap(true);
    mLogSize = new QLabel;
    mLogSize->setObjectName(u"hint"_s);
    mClearLogs = new QPushButton(tr("Clear Logs"));
    mClearLogs->setToolTip(tr("Delete all logs"));
    auto *switches = new QGridLayout;
    switches->setHorizontalSpacing(10);
    switches->setVerticalSpacing(4);
    switches->setColumnStretch(1, 1);
    switches->addWidget(mKnown.title, 0, 0);
    switches->addLayout(mKnown.buttons, 0, 1, 1, 3);
    switches->addWidget(mNearby.title, 1, 0);
    switches->addLayout(mNearby.buttons, 1, 1, 1, 3);
    switches->addWidget(mOthers, 2, 0);
    switches->addWidget(mOthersHint, 2, 1, 1, 2);
    switches->addWidget(mAnnounce, 2, 3);
    switches->addWidget(mLog, 3, 0);
    switches->addWidget(logHint, 3, 1);
    switches->addWidget(mLogSize, 3, 2);
    switches->addWidget(mClearLogs, 3, 3);
    for (QWidget *widget : {static_cast<QWidget *>(mLog), static_cast<QWidget *>(logHint), static_cast<QWidget *>(mLogSize)}) {
        widget->setToolTip(tr("What you search for, open and use, with one file for each time that VESC Desk runs. An agent can read "
                              "them to improve the search. They are only in %1").arg(QDir::toNativeSeparators(ActionLog::folder())));
    }

    mContent = new QWidget;
    mContent->setMaximumWidth(qRound(maxWidth * textZoom()));
    auto *layout = new QVBoxLayout(mContent);
    layout->setContentsMargins(12, 12, 12, 8);
    layout->setSpacing(6);
    layout->addWidget(title);
    layout->addLayout(ways);
    layout->addSpacing(10);
    layout->addWidget(sets);
    layout->addWidget(mText);
    layout->addWidget(mList, 1);
    layout->addStretch();
    layout->addLayout(switches);
    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addStretch();
    outer->addWidget(mContent, 100);
    outer->addStretch();

    connect(mLog, &QCheckBox::toggled, this, &ActionLog::setEnabled);
    connect(mClearLogs, &QPushButton::clicked, this, [this]() {
        ActionLog::clear();
        showLogSize();
    });
    connect(folder, &QPushButton::clicked, this, [this]() {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Open Working Folder"), mFolder);
        if (!chosen.isEmpty()) {
            mFolder = chosen;
            emit folderChosen(chosen);
            mText->setText(tr("Looking for them…"));
            find();
        }
    });
    connect(add, &QPushButton::clicked, this, &StartPage::addWanted);
    connect(open, &QPushButton::clicked, this, &StartPage::openWanted);
    connect(mList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        emit chosen(mSets[mList->row(item)].path);
    });
    for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter}) {
        connect(new QShortcut(key, mList, nullptr, nullptr, Qt::WidgetShortcut), &QShortcut::activated, this, [this]() {
            const int row = mList->currentRow();
            if (row >= 0) {
                emit chosen(mSets[row].path);
            }
        });
    }
    mText->setText(tr("Looking for them…"));
}

StartPage::~StartPage()
{
    *mCancel = true;
}

void StartPage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        mContent->setMaximumWidth(qRound(maxWidth * textZoom()));
    }
}

// The list is the only thing here that scrolls, so it does that from everywhere
void StartPage::wheelEvent(QWheelEvent *event)
{
    QCoreApplication::sendEvent(mList->verticalScrollBar(), event);
}

void StartPage::setFolder(const QString &folder)
{
    // It is the home folder or the top one when it was started from the menu of the desktop
    if (!folder.isEmpty() && QFileInfo(folder).isDir() && (mFolder == QDir::homePath() || mFolder == QDir::rootPath())) {
        mFolder = folder;
    }
    find();
}

void StartPage::showOthers(bool allowed, const QStringList &connected)
{
    const QSignalBlocker blocker(mOthers);
    mOthers->setChecked(allowed);
    mOthersHint->setText(connected.isEmpty() ? tr("Let VESC Desk on your other computers go on with what is open here, over SSH.")
                                             : tr("Connected now: %1").arg(connected.join(", "_L1)));
    mAnnounce->setEnabled(allowed);
    if (!allowed) {
        mAnnounce->setChecked(false);
    }
    mOthers->show();
    mOthersHint->show();
    mAnnounce->show();
}

// Above the switches, where nothing else moves when one is found
void StartPage::showComputers(const QList<Computer> &known, const QList<Computer> &nearby)
{
    constexpr qsizetype most = 4; // The others are in the list of Another Computer
    fill(&mKnown, known.first(qMin(most, known.size())));
    fill(&mNearby, nearby.first(qMin(most, nearby.size())));
}

void StartPage::fill(ComputerRow *row, const QList<Computer> &computers)
{
    if (computers == row->computers) {
        return;
    }
    row->computers = computers;
    while (row->buttons->count() > computers.size() + 1) {
        QLayoutItem *item = row->buttons->takeAt(int(computers.size()));
        item->widget()->hide();
        item->widget()->deleteLater(); // It can be the one that was clicked
        delete item;
    }
    for (int i = 0; i < computers.size(); i++) {
        if (i == row->buttons->count() - 1) {
            auto *button = new QPushButton;
            button->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(button, &QPushButton::clicked, this, [this, row, i]() { emit computerChosen(QString(row->computers[i].address)); });
            connect(button, &QWidget::customContextMenuRequested, this, [this, row, i, button](const QPoint &pos) {
                if (row == &mKnown) {
                    QMenu *menu = makeMenu(this);
                    menu->addAction(tr("Remove from This List"), this, [this, address = row->computers[i].address]() { emit computerRemoved(address); });
                    menu->popup(button->mapToGlobal(pos));
                }
            });
            row->buttons->insertWidget(i, button);
        }
        const Computer &computer = computers[i];
        const QString state = computer.state == Computers::Open ? tr("VESC Desk is open there.")
                              : computer.state == Computers::On ? tr("It is on. Whether VESC Desk is open there is seen when you connect.")
                              : computer.state == Computers::Silent ? tr("It does not answer now.") : tr("It is not known yet if it is on.");
        auto *button = static_cast<QPushButton *>(row->buttons->itemAt(i)->widget());
        button->setText(buttonText(button->fontMetrics().elidedText(computer.name, Qt::ElideMiddle, qRound(longestComputer * textZoom()))));
        button->setIcon(stateIcon(computer.state));
        button->setToolTip(plainTip(state + u'\n' + tr("Opens %1 with SSH, which asks you the first time whether it is the right computer.").arg(computer.address)));
    }
    row->title->setVisible(!computers.isEmpty());
}

void StartPage::showLogSize()
{
    const ActionLog::Size size = ActionLog::size();
    mLogSize->setText((size.count == 1 ? tr("1 log, %1") : tr("%1 logs, %2").arg(size.count)).arg(QLocale().formattedDataSize(size.bytes)));
    mClearLogs->setEnabled(size.count > 0);
}

void StartPage::find()
{
    showLogSize();
    mPool.start([this, folder = mFolder, cancel = mCancel]() {
        const QList<RepoSetFile> sets = findRepoSets(folder, cancel);
        // The pool is a part of this, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, sets]() { fill(sets); }, Qt::QueuedConnection);
    });
}

void StartPage::fill(const QList<RepoSetFile> &sets)
{
    mSets = sets;
    mList->clear();
    for (const RepoSetFile &set : sets) {
        auto *item = new QListWidgetItem(set.title, mList);
        item->setToolTip(tr("Opens in its own tab, as it was the last time"));
    }
    const QString folder = shortPath(mFolder);
    mList->setVisible(!sets.isEmpty());
    mText->setText(sets.isEmpty()
        ? tr("Repositories that belong together can be opened at once with a Markdown file. None was found around %1.\n\n"
             "To make one, add the folders and choose Save as Repository Set in the menu. Or write a list with links to the folders:\n"
             "- [firmware](../firmware): What it is\n\n"
             "Or ask an agent: “Make a VESC Desk set of these repositories, see %2 --help”").arg(folder, programPath())
        : tr("Click one to open it. These were opened before or are repository sets around %1, the last changed first.").arg(folder));
}
