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

#include "browsedialog.h"
#include "dialogs.h"
#include "symbols.h"
#include "theme.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

BrowseDialog::BrowseDialog(const std::shared_ptr<RepoSource> &source, const QString &title, const QString &folder, bool withFiles, QWidget *parent)
    : QDialog(parent), mSource(source), mWithFiles(withFiles)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(title);
    auto makeButton = [](const QString &text, const QString &tip) {
        auto *button = new QPushButton(text);
        button->setAutoDefault(false); // Enter is for the path and the list
        button->setToolTip(tip);
        return button;
    };
    mUp = makeButton(QString(), tr("The folder that this one is in (Alt+Up)"));
    mUp->setIcon(symbolIcon(u"up"_s));
    mUp->setShortcut(Qt::ALT | Qt::Key_Up);
    mHome = makeButton(QString(), tr("The home folder"));
    mHome->setIcon(symbolIcon(u"home"_s));
    mPath = new QLineEdit;
    mPath->setToolTip(tr("Write a path here, also of a hidden folder, and press Enter to go there"));
    auto *top = new QHBoxLayout;
    top->addWidget(mUp);
    top->addWidget(mHome);
    top->addWidget(mPath, 1);

    mList = new QListWidget;
    mHint = new QLabel;
    mHint->setObjectName(u"hint"_s);
    mHint->setTextFormat(Qt::PlainText);
    mHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mAdd = makeButton(tr("Add"), tr("Add what is selected, or the folder that is shown when nothing is"));
    setStyleProperty(mAdd, "primary", true);
    auto *cancel = makeButton(tr("Cancel"), QString());
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(mHint, 1);
    bottom->addWidget(mAdd);
    bottom->addWidget(cancel);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(mList, 1);
    layout->addLayout(bottom);
    resize(560, 440);

    mPool.setMaxThreadCount(2);
    connect(mUp, &QPushButton::clicked, this, [this]() { go(mNow.path.section(u'/', 0, -2) + (mNow.path.count(u'/') > 1 ? QString() : u"/"_s)); });
    connect(mHome, &QPushButton::clicked, this, [this]() { go(QString()); });
    connect(mPath, &QLineEdit::returnPressed, this, [this]() { go(mPath->text()); });
    connect(mList, &QListWidget::itemActivated, this, &BrowseDialog::enter);
    connect(mList, &QListWidget::itemSelectionChanged, this, [this]() {
        mPath->setText(mNow.path); // And not one that was written before that
        update();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(mAdd, &QPushButton::clicked, this, [this]() {
        if (mPath->text() == mNow.path) {
            accept();
        } else {
            go(mPath->text());
            mAddsIt = true;
        }
    });
    connect(this, &QDialog::accepted, this, [this]() { emit chosen(path(), mNow.path); });
    mList->setFocus();
    update();
    go(folder);
}

BrowseDialog::~BrowseDialog()
{
    *mClosed = true;
    mPool.waitForDone();
}

void BrowseDialog::go(const QString &folder)
{
    const int number = ++mAsked;
    mAddsIt = false;
    mPool.start([this, folder, number, source = mSource, withFiles = mWithFiles, closed = mClosed]() {
        const FolderNow now = source->folder(folder, withFiles, closed);
        QMetaObject::invokeMethod(this, [this, folder, number, now]() {
            if (number == mAsked && !*mClosed) {
                const bool addsIt = mAddsIt;
                mAddsIt = false;
                if (now.path.isEmpty()) {
                    mHint->setText(tr("There is no folder %1").arg(folder));
                } else {
                    show(now);
                }
                if (addsIt && !now.path.isEmpty()) {
                    mList->setCurrentRow(-1);
                    accept();
                }
            }
        });
    });
}

void BrowseDialog::show(const FolderNow &now)
{
    const QString from = mNow.path;
    mNow = now;
    mPath->setText(now.path);
    mList->clear();
    for (const FolderNow::Entry &entry : now.entries) {
        const QString symbol = entry.kind == FolderNow::File ? u"page"_s : entry.kind == FolderNow::Repository ? u"commits"_s : u"tabs"_s;
        auto *item = new QListWidgetItem(symbolIcon(symbol, entry.kind == FolderNow::Repository ? colors().accentText : colors().muted), entry.name, mList);
        item->setToolTip(entry.kind == FolderNow::Repository ? tr("A git repository") : QString());
        if (from == now.path + (now.path.endsWith(u'/') ? u""_s : u"/"_s) + entry.name) { // Where the user was before going up
            mList->setCurrentItem(item);
        }
    }
    update();
}

QString BrowseDialog::path() const
{
    const QList<QListWidgetItem *> selected = mList->selectedItems();
    return selected.isEmpty() ? mNow.path : mNow.path + (mNow.path.endsWith(u'/') ? QString() : u"/"_s) + selected[0]->text();
}

void BrowseDialog::enter()
{
    const FolderNow::Entry entry = mNow.entries.value(mList->currentRow());
    if (entry.kind == FolderNow::File) {
        accept();
    } else {
        go(path());
    }
}

void BrowseDialog::update()
{
    mHint->setText(path());
    mHint->setToolTip(plainTip(path()));
    mUp->setEnabled(mNow.path.size() > 1);
    mAdd->setEnabled(!mNow.path.isEmpty());
}
