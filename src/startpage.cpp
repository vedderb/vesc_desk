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

#include "startpage.h"
#include "actionlog.h"
#include "agentclient.h"
#include "dialogs.h"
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
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QStyle>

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
            side == Qt::AlignLeft ? rect.setLeft(rect.left() + width) : rect.setRight(rect.right() - width);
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
    auto *open = addWay(tr("Open File…"), tr("A Markdown page to read or edit, a repository set (.md) or a tab that you saved (.repowatch)."),
                        tr("Opens in its own tab"));
#ifdef HAS_TERMINAL
    auto *computer = addWay(tr("Another Computer…"), tr("Go on with what is open in RepoWatch on another computer, over SSH."),
                            tr("What runs in them runs there, and goes on when you leave"));
    connect(computer, &QPushButton::clicked, this, &StartPage::computerWanted);
#endif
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
        widget->setToolTip(tr("RepoWatch on another computer can show the repositories and terminals of this one and work in them. Only who can log in here with\n"
                              "SSH can do that, so its server has to run on this computer. RepoWatch itself can not be reached from the network."));
        widget->hide();
    }
    mAnnounce = new QPushButton(tr("Show in Network"));
    mAnnounce->setCheckable(true);
    mAnnounce->setToolTip(tr("RepoWatch on other computers in the same network lists this one on its Home tab, so that you do not have to write its\n"
                             "address. For that the names of this computer and of your user are sent to all in the network, and nothing else.\n"
                             "It is off again when RepoWatch is closed."));
    mAnnounce->hide();
    connect(mOthers, &QCheckBox::toggled, this, &StartPage::othersAllowed);
    connect(mAnnounce, &QPushButton::toggled, this, &StartPage::announceWanted);
    mNearbyTitle = new QLabel(tr("In this network"));
    mNearbyTitle->hide();
    mNearby = new QHBoxLayout;
    mNearby->setSpacing(6);
    mNearby->addStretch();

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
    switches->addWidget(mNearbyTitle, 0, 0);
    switches->addLayout(mNearby, 0, 1, 1, 3);
    switches->addWidget(mOthers, 1, 0);
    switches->addWidget(mOthersHint, 1, 1, 1, 2);
    switches->addWidget(mAnnounce, 1, 3);
    switches->addWidget(mLog, 2, 0);
    switches->addWidget(logHint, 2, 1);
    switches->addWidget(mLogSize, 2, 2);
    switches->addWidget(mClearLogs, 2, 3);
    for (QWidget *widget : {static_cast<QWidget *>(mLog), static_cast<QWidget *>(logHint), static_cast<QWidget *>(mLogSize)}) {
        widget->setToolTip(tr("What you search for, open and use, with one file for each time that RepoWatch runs. An agent can read "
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
            if (const int row = mList->currentRow(); row >= 0) {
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
    mOthersHint->setText(connected.isEmpty() ? tr("Let RepoWatch on your other computers go on with what is open here, over SSH.")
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
void StartPage::showNearby(const QList<std::pair<QString, QString>> &computers)
{
    while (mNearby->count() > 1) {
        QLayoutItem *item = mNearby->takeAt(0);
        item->widget()->hide();
        item->widget()->deleteLater(); // It can be the one that was clicked
        delete item;
    }
    for (const auto &[name, address] : computers) {
        auto *button = new QPushButton(QString(name).replace(u'&', "&&"_L1));
        button->setToolTip(plainTip(tr("RepoWatch is open there. Opens %1 with SSH, which asks you the first time whether it is the right computer.")
                                    .arg(address)));
        connect(button, &QPushButton::clicked, this, [this, address]() { emit computerChosen(address); });
        mNearby->insertWidget(mNearby->count() - 1, button);
    }
    mNearbyTitle->setVisible(!computers.isEmpty());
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
             "Or ask an agent: “Make a RepoWatch set of these repositories, see %2 --help”").arg(folder, programPath())
        : tr("Click one to open it. These were opened before or are repository sets around %1, the last changed first.").arg(folder));
}
