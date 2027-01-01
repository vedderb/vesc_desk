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

#include "pagetab.h"
#include "../spelling/spellcheck.h"
#include "askdialog.h"
#include "config.h"
#include "markdownedit.h"
#include "dialogs.h"
#include "findbar.h"
#include "menus.h"
#include "pageview.h"
#include "placelabel.h"
#include "reposet.h"
#include "reviewpanel.h"
#include "sidesplitter.h"
#include "textchanges.h"
#include "theme.h"
#include "workspace.h"
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMimeDatabase>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QToolButton>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

constexpr int checkMs = 150; // Programs write files in several steps
constexpr int saveMs = 1000;
constexpr int pictureMs = 50; // More of them can come
constexpr double slowMs = 60; // Pages that take longer to draw get a new text size first when the user pauses
constexpr int zoomPauseMs = 200;
constexpr qint64 largestFile = 5 * 1024 * 1024; // The layout of a larger page would take minutes
const QByteArray byteOrderMark("\xef\xbb\xbf");

bool hasWindowsLines(const QByteArray &data)
{
    const qsizetype end = data.indexOf('\n');
    return end > 0 && data[end - 1] == '\r';
}

QString decoded(const QByteArray &data)
{
    QString text = QString::fromUtf8(data.startsWith(byteOrderMark) ? data.sliced(byteOrderMark.size()) : data);
    return hasWindowsLines(data) ? text.replace("\r\n"_L1, "\n"_L1) : text;
}

// The text as the file was, with its kind of lines
QByteArray encoded(QString text, const QByteArray &before)
{
    if (hasWindowsLines(before)) {
        text.replace(u'\n', "\r\n"_L1);
    }
    return (before.startsWith(byteOrderMark) ? byteOrderMark : QByteArray()) + text.toUtf8();
}

bool readFile(const QString &path, QByteArray *data)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > largestFile) {
        return false;
    }
    *data = file.readAll();
    return file.error() == QFileDevice::NoError;
}

} // namespace

QString PageTab::newState(const QString &page)
{
    const QString file = u"%1/tabs/page-%2.vesc_desk"_s.arg(configFolder(), QUuid::createUuid().toString(QUuid::Id128).left(12));
    QSettings(file, QSettings::IniFormat).setValue("page"_L1, QFileInfo(page).absoluteFilePath());
    return file;
}

QString PageTab::pageIn(const QString &stateFile)
{
    return QSettings(stateFile, QSettings::IniFormat).value("page"_L1).toString();
}

PageTab::PageTab(const QString &stateFile, QWidget *parent, const std::shared_ptr<RepoSource> &source)
    : Tab(parent), mSettings(stateFile, QSettings::IniFormat), mSource(source)
{
    setObjectName(u"page"_s);
    setAttribute(Qt::WA_StyledBackground);

    mOutline = new QListWidget;
    mOutline->setObjectName(u"outline"_s);
    mOutline->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mOutline->setTextElideMode(Qt::ElideRight);
    mOutline->setFocusPolicy(Qt::NoFocus);
    mEdit = new MarkdownEdit;
    mView = new PageView;
    mView->setSource(mSource);
    mSplitter = new SideSplitter(200, this);
    mSplitter->addWidget(mOutline);
    mSplitter->addWidget(mEdit);
    mSplitter->addWidget(mView);
    mSplitter->setStretchFactor(0, 0);
    mSplitter->setStretchFactor(1, 1);
    mSplitter->setStretchFactor(2, 1);
    mSplitter->setSizes({200, 500, 500});

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    makeBar();
    layout->addWidget(mChangedBar);
    layout->addWidget(mPlacesBar);
    layout->addWidget(mSplitter, 1);
    layout->addWidget(mFind);
    makeCommands();

    connect(mView, &PageView::linkClicked, this, &PageTab::follow);
    connect(mOutline, &QListWidget::itemClicked, this, [this](const QListWidgetItem *item) { showLine(item->data(Qt::UserRole).toInt()); });
    connect(mEdit, &QPlainTextEdit::textChanged, this, [this]() {
        if (!mLoading) {
            if (mBefore) {
                mBefore.reset();
                showChanges();
            }
            // Large pages take longer, and typing should not have to wait for them
            mRenderTimer.start(qBound(120, int(mRenderMs * 3), 2000));
            mSaveTimer.start();
            emit stateChanged();
        }
    });
    connect(mView, &PageView::pictureCame, this, [this]() { mRenderTimer.start(pictureMs); });
    connect(mEdit->document(), &QTextDocument::modificationChanged, this, &PageTab::updateBar);
    // Both show the same place, no matter which one is scrolled
    connect(mEdit->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (!mSyncing && mMode == Both) {
            mSyncing = true;
            mView->showLine(mEdit->topLine());
            mSyncing = false;
        }
        scrolled();
    });
    connect(mView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (!mSyncing && mMode == Both) {
            mSyncing = true;
            mEdit->showLine(mView->topLine());
            mSyncing = false;
        }
        scrolled();
    });

    mCheckTimer.setSingleShot(true);
    mCheckTimer.setInterval(checkMs);
    connect(&mCheckTimer, &QTimer::timeout, this, &PageTab::check);
    connect(&mWatcher, &QFileSystemWatcher::fileChanged, &mCheckTimer, qOverload<>(&QTimer::start));
    connect(&mWatcher, &QFileSystemWatcher::directoryChanged, &mCheckTimer, qOverload<>(&QTimer::start));
    mRenderTimer.setSingleShot(true);
    connect(&mRenderTimer, &QTimer::timeout, this, &PageTab::render);
    mSaveTimer.setSingleShot(true);
    mSaveTimer.setInterval(saveMs);
    connect(&mSaveTimer, &QTimer::timeout, this, &PageTab::saveAll);

    if (!isLocal()) { // The rest comes with setShared
        mVisits.append(Visit());
        setMode(Mode(qBound(int(Read), mSettings.value("mode"_L1).toInt(), int(Edit))));
        return;
    }

    // As it was
    const QStringList paths = mSettings.value("visits"_L1).toStringList();
    const QStringList lines = mSettings.value("lines"_L1).toStringList();
    for (qsizetype i = 0; i < paths.size() && i < lines.size(); i++) {
        mVisits.append({paths[i], lines[i].toDouble()});
    }
    mVisit = qBound(0, mSettings.value("visit"_L1).toInt(), qMax(0, int(mVisits.size()) - 1));
    if (mVisits.isEmpty()) {
        mVisits.append({mSettings.value("page"_L1).toString()});
    }
    const double line = mSettings.value("line"_L1, 1).toDouble();
    mSplitter->restore(mSettings.value("splitter"_L1).toByteArray());
    mOutlineButton->setChecked(mSettings.value("outline"_L1, true).toBool());
    load(mSettings.value("page"_L1).toString());
    const QStringList describes = mSettings.value("describes"_L1).toStringList();
    if (describes.size() == 2) {
        setDescription(describes[0], describes[1]);
    }
    if (mSettings.contains("text"_L1) && (mMissing || mCannotEdit.isEmpty())) {
        // It was not saved, and the file can be another one by now or not be there any more
        const QByteArray disk = mDisk;
        mCannotEdit.clear();
        mEdit->setReadOnly(false);
        mChangedBar->hide();
        mDisk = mSettings.value("before"_L1).toByteArray();
        mEdit->changeText(mSettings.value("text"_L1).toString());
        mEdit->document()->setModified(true);
        render();
        if (mMissing) {
            showMissing();
        } else if (disk != mDisk) {
            check();
        }
    }
    setMode(Mode(qBound(int(Read), mSettings.value("mode"_L1).toInt(), int(Edit))));
    mFirstLine = line;
}

PageTab::~PageTab()
{
    mLoading = true;
}

void PageTab::makeBar()
{
    auto makeArrow = [](Qt::ArrowType arrow, const QString &tip) {
        auto *button = new QToolButton;
        button->setArrowType(arrow);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip(tip);
        return button;
    };
    mBack = makeArrow(Qt::LeftArrow, tr("Back (Alt+Left)"));
    mForward = makeArrow(Qt::RightArrow, tr("Forward (Alt+Right)"));
    connect(mBack, &QToolButton::clicked, this, [this]() { visit(-1); });
    connect(mForward, &QToolButton::clicked, this, [this]() { visit(1); });

    mOutlineButton = new QToolButton;
    mOutlineButton->setText(tr("Contents"));
    mOutlineButton->setCheckable(true);
    mOutlineButton->setFocusPolicy(Qt::NoFocus);
    mOutlineButton->setToolTip(tr("The headings of the page, to go to one of them"));
    connect(mOutlineButton, &QToolButton::toggled, this, [this]() { showOutline(); mSaveTimer.start(); });

    mPlace = new PlaceLabel;

    mOpenSet = new QPushButton(tr("Open Repositories"));
    mOpenSet->setToolTip(tr("This page lists repositories. Opens them together in a tab, to see their changes"));
    mOpenSet->setFocusPolicy(Qt::NoFocus);
    connect(mOpenSet, &QPushButton::clicked, this, [this]() { isLocal() ? emit openWanted(mPath) : emit actionWanted(OpenSet); });

    mTools = new QWidget;
    auto *tools = new QHBoxLayout(mTools);
    tools->setContentsMargins(0, 0, 0, 0);
    tools->setSpacing(1);
    auto addTool = [&](const QString &text, const QString &tip, auto function) {
        auto *button = new QToolButton;
        button->setText(text);
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QToolButton::clicked, this, function);
        tools->addWidget(button);
        return button;
    };
    QFont font;
    font.setBold(true);
    addTool(tr("B"), tr("Bold (Ctrl+B)"), [this]() { mEdit->mark(u"**"_s); })->setFont(font);
    font.setBold(false);
    font.setItalic(true);
    addTool(tr("I"), tr("Italic (Ctrl+I)"), [this]() { mEdit->mark(u"*"_s); })->setFont(font);
    addTool(u"<>"_s, tr("Code"), [this]() { mEdit->mark(u"`"_s); });
    addTool(tr("Link"), tr("Link (Ctrl+K). An address that is pasted on selected text makes a link too"), [this]() { mEdit->makeLink(); });

    auto *modes = new QWidget;
    modes->setObjectName(u"modes"_s);
    auto *modeLayout = new QHBoxLayout(modes);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(0);
    mModes = new QButtonGroup(this);
    const QList<std::pair<QString, QString>> names{{tr("Read"), tr("Only the page")},
                                                   {tr("Both"), tr("The text and the page next to each other")},
                                                   {tr("Edit"), tr("Only the text")}};
    for (int i = 0; i < names.size(); i++) {
        auto *button = new QToolButton;
        button->setText(names[i].first);
        button->setToolTip(names[i].second);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        mModes->addButton(button, i);
        modeLayout->addWidget(button);
    }
    connect(mModes, &QButtonGroup::idClicked, this, [this](int id) { setMode(Mode(id)); });

    mSave = new QPushButton(tr("Save"));
    mSave->setToolTip(tr("Writes the file (Ctrl+S). What is not saved is still here after a restart"));
    mSave->setFocusPolicy(Qt::NoFocus);
    connect(mSave, &QPushButton::clicked, this, &PageTab::save);

    mCopy = new QPushButton(tr("Copy"));
    mCopy->setToolTip(tr("Copies the text, to paste it as the description of the pull request"));
    mCopy->setFocusPolicy(Qt::NoFocus);
    mCopy->hide();
    connect(mCopy, &QPushButton::clicked, this, [this]() { QGuiApplication::clipboard()->setText(mEdit->text()); });
    auto *ask = new QPushButton(tr("Ask…"));
    ask->setToolTip(tr("Tell an agent what to change, on all of the page or on the text that you select. What it changes is pointed out (Ctrl+Return)"));
    ask->setFocusPolicy(Qt::NoFocus); // The selection stays
    connect(ask, &QPushButton::clicked, this, &PageTab::askWanted);

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(3, 2, 4, 2);
    bar->setSpacing(3);
    bar->addWidget(mBack);
    bar->addWidget(mForward);
    bar->addWidget(mOutlineButton);
    bar->addSpacing(3);
    bar->addWidget(mPlace, 1);
    bar->addWidget(mOpenSet);
    bar->addWidget(mTools);
    bar->addSpacing(3);
    bar->addWidget(modes);
    bar->addWidget(mSave);
    bar->addWidget(mCopy);
    bar->addWidget(ask);
    static_cast<QVBoxLayout *>(layout())->addLayout(bar);

    mChangedBar = new QWidget;
    mChangedBar->setObjectName(u"asked"_s);
    mChangedBar->setAttribute(Qt::WA_StyledBackground);
    auto *changed = new QHBoxLayout(mChangedBar);
    changed->setContentsMargins(8, 2, 4, 2);
    mChangedText = new QLabel;
    mChangedText->setWordWrap(true);
    mLoadIt = new QPushButton;
    mKeepMine = new QPushButton;
    changed->addWidget(mChangedText, 1);
    changed->addWidget(mLoadIt);
    changed->addWidget(mKeepMine);
    mChangedBar->hide();
    connect(mLoadIt, &QPushButton::clicked, this, [this]() { act(Load); });
    connect(mKeepMine, &QPushButton::clicked, this, [this]() { act(KeepMine); });

    mPlacesBar = new QWidget;
    mPlacesBar->setObjectName(u"changedPlaces"_s);
    mPlacesBar->setAttribute(Qt::WA_StyledBackground);
    auto *places = new QHBoxLayout(mPlacesBar);
    places->setContentsMargins(8, 2, 4, 2);
    mPlacesText = new QLabel;
    mPlacesText->setTextFormat(Qt::PlainText);
    mPlacesText->setWordWrap(true);
    auto *next = new QPushButton(tr("Next"));
    next->setToolTip(tr("Goes to the next place that another program changed,\nand says what was removed there"));
    next->setFocusPolicy(Qt::NoFocus);
    connect(next, &QPushButton::clicked, this, &PageTab::showNextPlace);
    auto *done = new QPushButton(tr("Done"));
    done->setToolTip(tr("Takes the marks away, until the file is changed again"));
    done->setFocusPolicy(Qt::NoFocus);
    connect(done, &QPushButton::clicked, this, [this]() {
        mBefore.reset();
        showChanges();
        emit stateChanged();
    });
    places->addWidget(mPlacesText, 1);
    places->addWidget(next);
    places->addWidget(done);
    mPlacesBar->hide();

    mFind = new FindBar;
    connect(mFind, &FindBar::wanted, this, [this](const QString &text, bool backward) {
        mFind->setFound(mMode == Read ? findAround(mView, text, backward) : findAround(mEdit, text, backward));
    });
    connect(mFind, &FindBar::closed, this, [this]() { (mMode == Read ? static_cast<QWidget *>(mView) : mEdit)->setFocus(); });
}

void PageTab::makeCommands()
{
    Commands &menu = mCommands;
    menu.startGroup(tr("This Page"));
    menu.add(u"save"_s, tr("Save"), tr("Writes the file. What is not saved is still here after a restart."),
             QKeySequence::Save, [this]() { save(); });
    menu.add(u"edit"_s, tr("Read or Edit"), tr("Switches between the finished page and the text that makes it"),
             QKeySequence(), [this]() {
        setMode(mMode == Read ? Mode(mSettings.value("lastEdit"_L1, int(Both)).toInt()) : Read);
    });
    menu.add(u"find"_s, tr("Find in Text"), tr("Finds text in this page"),
             QKeySequence::Find, [this]() { startFind(); });
    menu.add(u"agent"_s, tr("Ask an Agent…"),
             tr("Tell an agent what to change, on all of the page or on the text that you select. What it changes is pointed out."),
             Qt::CTRL | Qt::Key_Return, [this]() { emit askWanted(); });
    menu.addRow(u"history"_s, tr("Where You Were"),
                tr("Back to the pages that you came from through links, and forward again, as in a web browser"), tr("Alt"),
                menu.make(tr("Back"), Qt::ALT | Qt::Key_Left, [this]() { visit(-1); }), nullptr,
                menu.make(tr("Forward"), Qt::ALT | Qt::Key_Right, [this]() { visit(1); }));
    menu.add(u"close"_s, tr("Close"), tr("Closes this page"),
             QKeySequence(), [this]() { emit closeWanted(); });
    menu.startGroup(tr("Text"));
    auto addEdit = [this, &menu](const QString &symbol, const QString &text, const QString &help, const QKeySequence &keys, auto function) {
        menu.add(symbol, text, help, keys, [this, function]() {
            if (mMode != Read && mCannotEdit.isEmpty()) {
                function();
            }
        });
    };
    addEdit(u"bold"_s, tr("Bold"),
            tr("Puts ** around the word or what is selected, or takes it away. This and those below only work while you edit."),
            Qt::CTRL | Qt::Key_B, [this]() { mEdit->mark(u"**"_s); });
    addEdit(u"italic"_s, tr("Italic"), tr("Puts * around the word or what is selected, or takes it away"),
            Qt::CTRL | Qt::Key_I, [this]() { mEdit->mark(u"*"_s); });
    addEdit(u"code"_s, tr("Code"), tr("Puts ` around the word or what is selected, or takes it away"),
            QKeySequence(), [this]() { mEdit->mark(u"`"_s); });
    addEdit(u"link"_s, tr("Link"), tr("Makes a link of what is selected. An address that is pasted on selected text does that too."),
            Qt::CTRL | Qt::Key_K, [this]() { mEdit->makeLink(); });
    addEdit(u"spelling"_s, tr("Check Spelling"),
            tr("Checks all of the page or what is selected, and underlines what it finds. Right-click there for suggestions."),
            Qt::Key_F7, [this]() { mEdit->spelling()->start(); });
    QAction *typed = menu.add(u"spelling"_s, tr("Check While Typing"),
                              tr("Underlines words that may be wrong while you write. Right-click on one for suggestions."),
                              QKeySequence(), [](bool on) {
        Spelling::setMode(on ? Spelling::WithDictionary : Spelling::NoCheck);
    });
    typed->setCheckable(true);
    typed->setChecked(Spelling::mode() != Spelling::NoCheck);
}

QString PageTab::title() const
{
    if (isDescription()) {
        return tr("Description of %1").arg(mBranch);
    }
    return QFileInfo(mPath).fileName() + (isChanged() ? u" *"_s : QString());
}

bool PageTab::isChanged() const
{
    return mEdit->document()->isModified();
}

// ---------------------------------------------------------------------------------------------------------------------
// The file
// ---------------------------------------------------------------------------------------------------------------------

void PageTab::load(const QString &path)
{
    mLoading = true;
    mPath = path;
    mBefore.reset();
    mEdit->setChanges({});
    mChangedBar->hide();
    QByteArray data;
    mMissing = !readFile(mPath, &data);
    mDisk = data;
    const QString text = decoded(data);
    mEdit->setPlainText(text);
    // The editor and the way back to bytes can not keep everything, and nothing is changed that the user did not change
    mCannotEdit = mMissing ? (QFileInfo(mPath).size() > largestFile ? tr("%1 is too large to be shown as a page.") : tr("%1 can not be read."))
                             .arg(QDir::toNativeSeparators(mPath))
                  : encoded(mEdit->text(), data) != data ? tr("This file is not UTF-8, or its lines end in different ways. It can be "
                                                               "read here, but not edited.") : QString();
    mEdit->setReadOnly(!mCannotEdit.isEmpty());
    mLoading = false;
    mEdit->document()->setModified(false);
    if (!mCannotEdit.isEmpty()) {
        showBar(mCannotEdit);
    }
    watch();
    render();
    updateBar();
}

void PageTab::loaded(const QByteArray &data)
{
    const QString text = decoded(data);
    if (!mCannotEdit.isEmpty() || encoded(text, data) != data) {
        const double before = line();
        load(mPath);
        showLine(before);
        return;
    }
    const QString before = mEdit->text();
    const double top = line();
    const double now = lineNow(before, text, int(top) - 1) + 1 + top - int(top);
    if (!mBefore) {
        mBefore = before;
    }
    mLoading = true;
    mDisk = data;
    mMissing = false;
    mEdit->changeText(text);
    mLoading = false;
    emit stateChanged();
    if (encoded(mEdit->text(), data) != data) { // The editor made something else of it
        load(mPath);
        return;
    }
    mEdit->document()->setModified(false);
    mChangedBar->hide();
    render();
    showLine(now);
    mSaveTimer.start();
}

void PageTab::watch()
{
    const QString folder = QFileInfo(mPath).path(); // Many programs write a new file and rename it
    const QStringList before = mWatcher.files() + mWatcher.directories();
    for (const QString &path : before) {
        if (path != folder) { // Also the same file, as the one that was replaced is watched for as long as another program has it open
            mWatcher.removePath(path);
        }
    }
    if (!before.contains(folder) && QFileInfo::exists(folder)) {
        mWatcher.addPath(folder);
    }
    if (QFileInfo::exists(mPath)) {
        mWatcher.addPath(mPath);
    }
}

void PageTab::check()
{
    if (!isLocal()) {
        return;
    }
    watch();
    QByteArray data;
    if (!QFileInfo::exists(mPath)) {
        if (!mMissing) {
            mMissing = true;
            mEdit->document()->setModified(mCannotEdit.isEmpty()); // The only copy is here now, when it has everything
            showMissing();
            updateBar();
            mSaveTimer.start();
        }
        return;
    }
    if (!readFile(mPath, &data)) {
        mUnreadable = true;
        showBar(tr("The file was changed, but it can not be read."));
        return;
    }
    const bool wasGone = mMissing || mUnreadable;
    mMissing = false;
    mUnreadable = false;
    const bool isMine = isChanged() && mEdit->text() != decoded(mDisk);
    if (data == mDisk) {
        if (wasGone) {
            mEdit->document()->setModified(isMine);
            if (mCannotEdit.isEmpty()) {
                mChangedBar->hide();
            } else {
                showBar(mCannotEdit);
            }
            updateBar();
        }
        return;
    }
    if (!isMine || decoded(data) == mEdit->text()) {
        loaded(data);
    } else {
        showBar(tr("Another program changed this file, and you have changes that are not saved."), tr("Load the File"), tr("Keep Mine"));
    }
}

bool PageTab::save()
{
    if (!mCannotEdit.isEmpty() || (!isChanged() && !mMissing)) {
        return true;
    } else if (!isLocal()) {
        emit actionWanted(Save);
        return true;
    }
    QByteArray now;
    if (QFileInfo::exists(mPath) && (!readFile(mPath, &now) || (now != mDisk && decoded(now) != mEdit->text()))) {
        check(); // The user chooses first
        return false;
    }
    const QByteArray data = encoded(mEdit->text(), mDisk);
    QSaveFile file(mPath);
    file.setDirectWriteFallback(true); // When only the file can be written, and not its folder
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        showBar(tr("%1 could not be saved: %2").arg(QDir::toNativeSeparators(mPath), file.errorString()));
        return false;
    }
    mDisk = data;
    mMissing = false;
    mChangedBar->hide();
    mEdit->document()->setModified(false);
    updateBar();
    saveAll();
    watch();
    return true;
}

bool PageTab::mayClose()
{
    if (!isChanged() || (isDescription() && save())) {
        return true;
    }
    const auto answer = showMessage(this, QMessageBox::Question, tr("Close"), tr("Save the changes in %1?").arg(QFileInfo(mPath).fileName()),
                                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Discard && !isLocal()) {
        emit actionWanted(Discard);
    }
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save());
}

bool PageTab::mayEnd()
{
    saveAll();
    return mIsKept || mayClose();
}

void PageTab::saveAll()
{
    mSaveTimer.stop();
    if (isDescription() && isLocal() && isChanged()) {
        save();
    }
    mVisits[mVisit].line = line();
    QStringList paths, lines;
    for (const Visit &visit : std::as_const(mVisits)) {
        paths.append(visit.path);
        lines.append(QString::number(visit.line));
    }
    mSettings.setValue("page"_L1, mPath);
    mSettings.setValue("line"_L1, line());
    mSettings.setValue("mode"_L1, int(mMode));
    mSettings.setValue("splitter"_L1, mSplitter->saveState());
    mSettings.setValue("outline"_L1, mOutlineButton->isChecked());
    mSettings.setValue("visits"_L1, paths);
    mSettings.setValue("lines"_L1, lines);
    mSettings.setValue("visit"_L1, mVisit);
    if (isChanged()) {
        mSettings.setValue("text"_L1, mEdit->text());
        mSettings.setValue("before"_L1, mDisk);
    } else {
        mSettings.remove("text"_L1);
        mSettings.remove("before"_L1);
    }
    mSettings.sync();
    mIsKept = mSettings.status() == QSettings::NoError;
}

// ---------------------------------------------------------------------------------------------------------------------
// The same page in a window on another computer
// ---------------------------------------------------------------------------------------------------------------------

QVariantMap PageTab::shared()
{
    QStringList paths, lines;
    for (const Visit &visit : std::as_const(mVisits)) {
        paths.append(visit.path);
        lines.append(QString::number(visit.line));
    }
    // How it is shown is only for a new copy, as each window has its own
    QVariantMap state{{u"line"_s, line()}, {u"mode"_s, int(mMode)}, {u"page/path"_s, mPath}, {u"page/disk"_s, mDisk}, {u"page/visits"_s, paths},
                      {u"page/lines"_s, lines}, {u"page/visit"_s, mVisit}, {u"page/missing"_s, mMissing}, {u"page/cannotEdit"_s, mCannotEdit},
                      {u"page/hasSet"_s, mHasSet}};
    if (isDescription()) {
        state.insert(u"page/describes"_s, QStringList{mRepo, mBranch});
    }
    if (!mChangedBar->isHidden()) {
        state.insert(u"page/bar"_s, QStringList{mChangedText->text(), mLoadIt->isHidden() ? QString() : mLoadIt->text(), mKeepMine->isHidden() ? QString() : mKeepMine->text()});
    }
    if (isChanged()) {
        state.insert(u"page/text"_s, mEdit->text());
    }
    if (mBefore) {
        state.insert(u"page/before"_s, *mBefore);
    }
    return state;
}

QVariantMap PageTab::alwaysTold(const QVariantMap &state) const
{
    QVariantMap told = state;
    told.remove(u"line"_s);
    told.remove(u"mode"_s);
    return told;
}

QVariantMap PageTab::merged(const QVariantMap &before, const QVariantMap &theirs, const QVariantMap &mine)
{
    const QString text = u"page/text"_s, disk = u"page/disk"_s;
    const auto textOf = [&](const QVariantMap &state) { return state.contains(text) ? state[text].toString() : decoded(state[disk].toByteArray()); };
    if (theirs["page/path"_L1] != mine["page/path"_L1]) {
        return theirs;
    }
    const QString old = textOf(before), here = textOf(mine), there = textOf(theirs);
    if (here != old && there != old) { // One was typed and the other one is in the file now. The user is asked, as what was typed is for the file before.
        return mine.contains(text) && !theirs.contains(text) ? mine : theirs;
    }
    // One of them can have saved it while the user went on in the other one
    QVariantMap state = theirs[disk] != before[disk] ? theirs : mine;
    const QString now = here != old ? here : there;
    state.remove(text);
    if (now != decoded(state[disk].toByteArray()) || state["page/missing"_L1].toBool()) {
        state.insert(text, now);
    }
    return state;
}

void PageTab::setShared(const QVariantMap &state)
{
    const QString path = state["page/path"_L1].toString();
    const bool isNew = path != mPath;
    if (isLocal() && isNew) {
        emit stateChanged(); // It went to another page meanwhile, which the other one has to know
        return;
    }
    const double wanted = state["line"_L1].toDouble();
    if (alwaysTold(state) == alwaysTold(shared())) { // Mostly it is only scrolled
        if (wanted != line()) {
            showLine(wanted);
        }
        return;
    }
    const QByteArray disk = mDisk;
    mDisk = state["page/disk"_L1].toByteArray();
    const bool isOther = isNew || disk != mDisk, hasText = state.contains(u"page/text"_s);
    const QString text = hasText ? state["page/text"_L1].toString() : decoded(mDisk);
    const bool isSame = !isNew && mEdit->text() == text;
    mPath = path;
    const QStringList paths = state["page/visits"_L1].toStringList(), lines = state["page/lines"_L1].toStringList();
    if (!paths.isEmpty() && paths.size() == lines.size()) {
        mVisits.clear();
        for (qsizetype i = 0; i < paths.size(); i++) {
            mVisits.append({paths[i], lines[i].toDouble()});
        }
        mVisit = qBound(0, state["page/visit"_L1].toInt(), int(mVisits.size()) - 1);
    }
    mBefore = state.contains(u"page/before"_s) ? std::optional(state["page/before"_L1].toString()) : std::nullopt;
    if (!isLocal()) { // The other one knows these
        mMissing = state["page/missing"_L1].toBool();
        mCannotEdit = state["page/cannotEdit"_L1].toString();
        mHasSet = state["page/hasSet"_L1].toBool();
        const QStringList describes = state["page/describes"_L1].toStringList();
        if (describes.size() == 2 && !isDescription()) {
            setDescription(describes[0], describes[1]);
        }
        mEdit->setReadOnly(!mCannotEdit.isEmpty());
        const QStringList bar = state["page/bar"_L1].toStringList();
        if (bar.size() == 3) {
            showBar(bar[0], bar[1], bar[2]);
        } else {
            mChangedBar->hide();
        }
    }
    mLoading = true;
    if (isNew) {
        mEdit->setPlainText(text);
    } else {
        mEdit->changeText(text);
    }
    mLoading = false;
    mEdit->document()->setModified(hasText);
    if (isOther) {
        mView->askAgain();
    }
    if (isSame) {
        showChanges();
    } else if (isNew || (isVisible() && mRenderMs < slowMs)) {
        render();
    } else {
        mRenderTimer.start(qBound(120, int(mRenderMs * 3), 2000));
    }
    if (wanted != line()) {
        showLine(wanted);
    }
    updateBar();
    if (isLocal()) {
        mSaveTimer.start();
        if (isOther) {
            check(); // What was changed there was for the file as it was before
        }
    }
}

void PageTab::act(Action action)
{
    if (!isLocal()) {
        emit actionWanted(action);
    } else if (action == Save) {
        save();
    } else if (action == Load) {
        QByteArray data;
        if (readFile(mPath, &data)) {
            loaded(data);
        }
    } else if (action == KeepMine) {
        readFile(mPath, &mDisk); // Saving writes over this one then
        mChangedBar->hide();
        updateBar();
        saveAll();
    } else if (action == Discard) {
        mEdit->document()->setModified(false); // It closes, or goes to another page
    } else if (action == Back || action == Forward) {
        const int to = mVisit + (action == Back ? -1 : 1);
        if (to >= 0 && to < mVisits.size() && (!isChanged() || mVisits[to].path == mPath)) { // It could have not been saved
            visit(to - mVisit);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The page
// ---------------------------------------------------------------------------------------------------------------------

void PageTab::render()
{
    QElapsedTimer timer;
    timer.start();
    mRenderTimer.stop();
    const double before = mView->topLine();
    mSyncing = true;
    if (mMode != Edit) {
        mView->setPage(mEdit->text(), QFileInfo(mPath).path());
        mView->showLine(mMode == Both ? mEdit->topLine() : before);
    }
    mSyncing = false;
    showChanges();
    mRenderMs = double(timer.elapsed());
    showOutline();
}

void PageTab::showChanges()
{
    const QList<TextPart> parts = mBefore ? newParts(*mBefore, mEdit->text()) : QList<TextPart>();
    mEdit->setChanges(parts);
    QList<int> lines;
    for (const TextPart &part : parts) {
        const int first = mEdit->document()->findBlock(int(part.start)).blockNumber() + 1;
        const int last = mEdit->document()->findBlock(int(part.start + part.length - 1)).blockNumber() + 1;
        for (int line = first; line <= last; line++) {
            lines.append(line);
        }
    }
    if (mMode != Edit) {
        mView->setChanges(lines);
    }

    const QList<ChangedPlace> places = mBefore ? changedPlaces(*mBefore, mEdit->text()) : QList<ChangedPlace>();
    if (places != mPlaces) {
        mPlaces = places;
        mShownPlace = -1;
        mPlacesText->setText(places.size() == 1 ? tr("Changed on disk: 1 place") : tr("Changed on disk: %1 places").arg(places.size()));
    }
    mPlacesBar->setVisible(!places.isEmpty());
}

void PageTab::showNextPlace()
{
    mShownPlace = (mShownPlace + 1) % int(mPlaces.size());
    const ChangedPlace &place = mPlaces[mShownPlace];
    QString text = tr("Place %1 of %2").arg(mShownPlace + 1).arg(mPlaces.size());
    if (!place.removed.isEmpty()) {
        constexpr int most = 120;
        text += tr(". Removed: %1").arg(place.removed.size() > most ? place.removed.left(most) + u'…' : place.removed);
    }
    mPlacesText->setText(text);
    showLine(qMax(1, place.line - 1)); // With a bit of what is above it
    emit stateChanged();
}

void PageTab::setDescription(const QString &repo, const QString &branch)
{
    mRepo = repo;
    mBranch = branch;
    mSettings.setValue("describes"_L1, QStringList{repo, branch});
    mCopy->show();
    mOutlineButton->hide();
    mBack->hide();
    mForward->hide();
    mEdit->setPlaceholderText(tr("What this branch changes, and why. An agent can write it: use Ask, and say what matters."));
    updateBar();
}

AskDialog *PageTab::ask(Workspace *workspace)
{
    if (isLocal() && !save()) {
        return nullptr; // The user chooses what to keep first
    }
    const bool inPage = mMode == Read || (mMode == Both && mView->textCursor().hasSelection() && !mEdit->textCursor().hasSelection());
    const QString selected = (inPage ? mView->textCursor() : mEdit->textCursor()).selection().toPlainText().trimmed();
    const auto lines = inPage ? mView->selectedLines() : mEdit->selectedLines();
    const QString name = QFileInfo(mPath).fileName();
    QString text = u"This is about the page %1, which I have open in VESC Desk.\n"_s.arg(mPath);
    if (isDescription()) {
        text += u"  It is the description of the pull request for the branch %1 in %2\n"_s.arg(mBranch, mRepo);
        const QList<Repo *> repos = workspace ? workspace->model()->repos() : QList<Repo *>();
        for (const Repo *repo : repos) {
            if (repo->path() == mRepo && repo->state().branch == mBranch) {
                text += ReviewPanel::about(repo);
            }
        }
    }
    if (!selected.isEmpty()) {
        text += u"  I selected this, %1 line %2:\n%3"_s.arg(inPage ? u"from the paragraph at"_s : u"from"_s,
                QString::number(lines.first) + (lines.second > lines.first ? u" to %1"_s.arg(lines.second) : QString()), codeBlock(selected));
    }
    text += u"  When I want something changed, write it to that file. The page is loaded again then, and what is different is pointed out.\n"_s;
    const QString title = isDescription() ? tr("The description") : name;
    const AskText about{selected.isEmpty() ? title : tr("The text that is selected in %1").arg(isDescription() ? tr("the description") : name), mPath, text};
    auto *dialog = new AskDialog(workspace ? workspace->agents() : nullptr, workspace ? workspace->terminals() : nullptr, workspace ? workspace->chats() : nullptr,
                                 workspace && isDescription() ? workspace->viewer() : nullptr, {}, mWish, this, {about});
    connect(dialog, &AskDialog::wishChanged, this, [this](const QString &wish) { mWish = wish; });
    dialog->show();
    return dialog;
}

void PageTab::updateBar()
{
    const QFileInfo info(mPath);
    mPlace->setPlace({QColor(), QString(), info.fileName(), info.path(), QString(), mPath, isLocal()});
    mBack->setEnabled(mVisit > 0);
    mForward->setEnabled(mVisit + 1 < mVisits.size());
    if (isLocal()) {
        mHasSet = !readRepoSet(mPath).repos.isEmpty();
    }
    mOpenSet->setVisible(mHasSet);
    mTools->setVisible(mMode != Read && mCannotEdit.isEmpty());
    const bool canSave = mCannotEdit.isEmpty() && (isChanged() || mMissing);
    mSave->setVisible((mMode != Read || canSave) && !isDescription());
    mSave->setEnabled(canSave);
    setStyleProperty(mSave, "primary", canSave);
    emit titleChanged();
    emit stateChanged();
}

void PageTab::setMode(Mode mode)
{
    const double before = line();
    mMode = mode;
    setFocusProxy(mode == Read ? static_cast<QWidget *>(mView) : mEdit);
    mModes->button(mode)->setChecked(true);
    mEdit->setVisible(mode != Read);
    mView->setVisible(mode != Edit);
    if (mode != Read) {
        mSettings.setValue("lastEdit"_L1, int(mode));
        mLoading = true; // Colors are not a change of the text
        mEdit->start();
        mLoading = false;
        if (mCannotEdit.isEmpty() && Spelling::mode() != Spelling::NoCheck) {
            mEdit->spelling()->startSilent();
        }
        mEdit->setFocus();
    } else {
        mView->setFocus();
    }
    render();
    updateBar();
    mSaveTimer.start();
    QTimer::singleShot(0, this, [this, before]() { showLine(mWasShown ? before : mFirstLine); }); // They have another size then
}

double PageTab::line() const
{
    return !mWasShown ? mFirstLine : mMode == Read ? mView->topLine() : mEdit->topLine();
}

void PageTab::showLine(double line)
{
    mFirstLine = line;
    mSyncing = true;
    mEdit->showLine(line);
    if (mMode != Edit) {
        mView->showLine(line);
    }
    mSyncing = false;
    showPlace();
}

void PageTab::showOutline()
{
    const auto &headings = mView->headings();
    const bool show = mOutlineButton->isChecked() && headings.size() > 1 && mMode != Edit;
    mOutlineButton->setEnabled(headings.size() > 1 && mMode != Edit);
    mOutline->setVisible(show);
    if (!show) {
        return;
    }
    const auto top = std::min_element(headings.cbegin(), headings.cend(), [](const auto &a, const auto &b) { return a.level < b.level; });
    // Only what is different, so that it does not flicker while the page is edited
    while (mOutline->count() > headings.size()) {
        delete mOutline->takeItem(mOutline->count() - 1);
    }
    for (int i = 0; i < headings.size(); i++) {
        if (i == mOutline->count()) {
            mOutline->addItem(QString());
        }
        QListWidgetItem *item = mOutline->item(i);
        item->setText(QString((headings[i].level - top->level) * 3, u' ') + headings[i].text);
        item->setToolTip(plainTip(headings[i].text));
        item->setData(Qt::UserRole, headings[i].line);
    }
    showPlace();
}

void PageTab::showPlace()
{
    if (mOutline->isHidden()) {
        return;
    }
    const double top = line() + 0.5;
    int row = 0;
    while (row + 1 < mOutline->count() && mOutline->item(row + 1)->data(Qt::UserRole).toInt() <= top) {
        row++;
    }
    mOutline->setCurrentRow(row);
}

void PageTab::colorsChanged()
{
    mLoading = true;
    mEdit->colorsChanged();
    mLoading = false;
    render();
    updateBar();
}

void PageTab::zoomChanged()
{
    if (!isVisible()) {
        mZoomChanged = true;
        return;
    }
    mZoomChanged = false;
    const double before = line();
    if (mRenderMs < slowMs) {
        render();
    } else {
        mRenderTimer.start(zoomPauseMs);
    }
    showLine(before);
}

void PageTab::showEvent(QShowEvent *event)
{
    Tab::showEvent(event);
    if (!mWasShown) {
        QTimer::singleShot(0, this, [this]() { // It has its size then
            mWasShown = true;
            showLine(mFirstLine);
        });
    }
    if (mZoomChanged) {
        zoomChanged();
    }
}

void PageTab::showMissing()
{
    showBar(mCannotEdit.isEmpty() ? tr("The file is not there any more. Save writes it again.") : tr("The file is not there any more."));
}

void PageTab::showBar(const QString &text, const QString &load, const QString &keep)
{
    mChangedText->setText(text);
    mLoadIt->setText(load);
    mLoadIt->setVisible(!load.isEmpty());
    mKeepMine->setText(keep);
    mKeepMine->setVisible(!keep.isEmpty());
    mChangedBar->show();
    emit stateChanged();
}

void PageTab::scrolled()
{
    showPlace();
    if (!mSyncing && !mLoading) {
        emit stateChanged();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Going somewhere
// ---------------------------------------------------------------------------------------------------------------------

QFileInfo PageTab::linked(const QUrl &url) const
{
    const QString relative = url.isLocalFile() ? url.toLocalFile() : url.path(QUrl::FullyDecoded);
    return QFileInfo(relative.isEmpty() ? mPath : QDir::cleanPath(QFileInfo(mPath).dir().absoluteFilePath(relative)));
}

void PageTab::follow(const QUrl &url, bool newTab)
{
    const QString scheme = url.scheme().toLower();
    if (scheme == "http"_L1 || scheme == "https"_L1 || scheme == "mailto"_L1) {
        QDesktopServices::openUrl(url);
        return;
    }
    if (!scheme.isEmpty() && scheme != "file"_L1) {
        return;
    }
    const QString relative = url.isLocalFile() ? url.toLocalFile() : url.path(QUrl::FullyDecoded);
    const QString anchor = url.fragment(QUrl::FullyDecoded);
    if (relative.isEmpty()) {
        if (!newTab) {
            showAnchor(anchor);
        } else if (isLocal()) {
            emit linkWanted(mPath, anchor, true);
        } else {
            emit actionWanted(Follow, url, true);
        }
        return;
    }
    if (!isLocal()) {
        emit actionWanted(Follow, url, newTab);
        return;
    }
    const QFileInfo info = linked(url);
    if (isMarkdown(info.filePath()) && info.isFile()) {
        emit linkWanted(info.filePath(), anchor, newTab || isChanged() || isDescription());
        return;
    }
    if (!info.exists()) {
        showBar(tr("There is no %1.").arg(QDir::toNativeSeparators(info.filePath())));
        return;
    }
    // Other files only when they can not run, as the page can be from anybody
    static const QStringList plain{QString(), u"txt"_s, u"log"_s, u"csv"_s}; // Scripts that Qt does not know are text too
    const bool isFolder = info.isDir() && !info.isBundle(); // Programs are folders on macOS
    const QString type = info.isDir() ? QString() : QMimeDatabase().mimeTypeForFile(info).name();
    const bool harmless = type.startsWith("image/"_L1) || type == "application/pdf"_L1
                          || (type == "text/plain"_L1 && plain.contains(info.suffix().toLower()));
    QDesktopServices::openUrl(QUrl::fromLocalFile(isFolder || harmless ? info.filePath() : info.path()));
}

void PageTab::go(const QString &path, const QString &anchor)
{
    mVisits[mVisit].line = line();
    mVisits.resize(mVisit + 1);
    mVisits.append({path});
    mVisit++;
    load(path);
    if (anchor.isEmpty() || !goTo(anchor)) {
        showLine(1);
    }
    saveAll();
}

bool PageTab::goTo(const QString &anchor)
{
    if (mMode == Edit) { // A link in another window, and the headings are not known here
        mView->setPage(mEdit->text(), QFileInfo(mPath).path());
    }
    const double line = mView->lineOf(anchor);
    if (line > 0) {
        showLine(line);
        mView->showAnchor(anchor);
        showPlace();
    }
    return line > 0;
}

void PageTab::showAnchor(const QString &anchor)
{
    if (anchor.isEmpty()) {
        return;
    }
    const double before = line();
    if (goTo(anchor)) {
        mVisits[mVisit].line = before;
        mVisits.resize(mVisit + 1);
        mVisits.append({mPath});
        mVisit++;
        updateBar();
    }
}

void PageTab::visit(int step)
{
    const QString path = mVisits.value(mVisit + step).path;
    if (path.isEmpty() || (path != mPath && !mayClose()) || mVisits.value(mVisit + step).path != path) { // The other window can have gone there meanwhile
        return;
    } else if (!isLocal() && path != mPath) {
        emit actionWanted(step < 0 ? Back : Forward);
        return;
    }
    mVisits[mVisit].line = line();
    mVisit += step;
    const Visit target = mVisits[mVisit];
    if (target.path != mPath) {
        load(target.path);
    }
    showLine(target.line);
    updateBar();
    saveAll();
}

void PageTab::startFind()
{
    mFind->open((mMode == Read ? mView->textCursor() : mEdit->textCursor()).selectedText());
}
