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

#include "filesearch.h"
#include "viewer.h"
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxShown = 100;
}

int matchScore(const QString &path, const QStringList &words)
{
    const qsizetype name = path.lastIndexOf(u'/') + 1;
    int score = 0;
    for (const QString &word : words) {
        const qsizetype pos = path.lastIndexOf(word, -1, Qt::CaseInsensitive);
        if (pos < 0) {
            return -1;
        }
        // The start of the name, somewhere in the name, or in one of the folders
        const qsizetype inName = path.indexOf(word, name, Qt::CaseInsensitive);
        score += inName == name ? 0 : inName > 0 ? 100 : 300;
    }
    return score + std::min(int(path.size() - name), 60) + std::min(int(name), 200) / 10;
}

FileSearch::FileSearch(const QList<Repo *> &repos, QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Go to File"));
    mText = new QLineEdit;
    mText->setPlaceholderText(tr("Parts of a name, folder or repository, and :120 for a line"));
    mText->installEventFilter(this);
    mList = new QListWidget;
    mList->setFocusPolicy(Qt::NoFocus);
    mList->setUniformItemSizes(true);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(mText);
    layout->addWidget(mList);
    auto *help = new QLabel(tr("Enter opens it, Ctrl+Enter keeps it open in a tab"));
    help->setEnabled(false);
    layout->addWidget(help);
    resize(760, 460);

    for (Repo *repo : repos) {
        mEntries.append({repo, QString(), 0});
        for (const FileChange &file : repo->state().files) {
            mEntries.append({repo, file.path, file.changed});
        }
    }
    search();

    // The files without changes come a moment later
    mPool.setMaxThreadCount(2);
    for (Repo *repo : repos) {
        QSet<QString> known;
        for (const FileChange &file : repo->state().files) {
            known.insert(file.path);
        }
        mPool.start([this, repo = QPointer<Repo>(repo), path = repo->path(), known]() {
            const QStringList files = listFiles(path);
            // This waits for the pool before it is gone
            QMetaObject::invokeMethod(this, [this, repo, files, known]() {
                for (const QString &file : files) {
                    if (!known.contains(file)) {
                        mEntries.append({repo, file, 0});
                    }
                }
                search();
            }, Qt::QueuedConnection);
        });
    }

    connect(mText, &QLineEdit::textChanged, this, &FileSearch::search);
    connect(mList, &QListWidget::itemClicked, this, [this]() { choose(false); });
}

void FileSearch::search()
{
    static const QRegularExpression lineEnd(u":\\d*$"_s);
    const QStringList words = mText->text().remove(lineEnd).split(u' ', Qt::SkipEmptyParts);

    struct Match { int score; const Entry *entry; };
    QList<Match> matches;
    for (const Entry &entry : std::as_const(mEntries)) {
        if (!entry.repo) {
            continue;
        }
        if (words.isEmpty() && !entry.path.isEmpty() && entry.changed == 0) {
            continue; // Only what has changes
        }
        // Words can also be from the name of the repository or its branch
        const QString place = entry.repo->name() + u' ' + entry.repo->state().branch;
        QStringList left;
        for (const QString &word : words) {
            if (entry.path.contains(word, Qt::CaseInsensitive) || !place.contains(word, Qt::CaseInsensitive)) {
                left.append(word);
            }
        }
        int score = entry.path.isEmpty() ? (left.isEmpty() ? 0 : -1) : matchScore(entry.path, left);
        if (score >= 0) {
            score += entry.path.isEmpty() ? 0 : left.size() < words.size() ? 40 : 10;
            matches.append({entry.changed > 0 ? score : score + 30, &entry});
        }
    }
    const qsizetype count = std::min<qsizetype>(matches.size(), maxShown);
    std::partial_sort(matches.begin(), matches.begin() + count, matches.end(), [](const Match &a, const Match &b) {
        if (a.score != b.score) {
            return a.score < b.score;
        }
        return a.entry->changed != b.entry->changed ? a.entry->changed > b.entry->changed : a.entry->path < b.entry->path;
    });

    mList->clear();
    for (qsizetype i = 0; i < count; i++) {
        const Entry &entry = *matches[i].entry;
        const qsizetype slash = entry.path.lastIndexOf(u'/');
        const QString text = entry.path.isEmpty() ? tr("%1 – all changes").arg(entry.repo->name())
                             : entry.path.mid(slash + 1) + (slash > 0 ? u"  –  "_s + entry.path.left(slash) : QString())
                               + u"  –  "_s + entry.repo->name() + (entry.changed > 0 ? tr("  (changed)") : QString());
        auto *item = new QListWidgetItem(colorIcon(entry.repo->color()), text, mList);
        item->setToolTip(entry.repo->place());
        item->setData(Qt::UserRole, entry.repo->path());
        item->setData(Qt::UserRole + 1, entry.path);
    }
    mList->setCurrentRow(0);
}

void FileSearch::choose(bool keep)
{
    const QListWidgetItem *item = mList->currentItem();
    if (!item) {
        return;
    }
    const QString repoPath = item->data(Qt::UserRole).toString();
    const int line = mText->text().contains(u':') ? mText->text().section(u':', -1).toInt() : 0;
    for (const Entry &entry : std::as_const(mEntries)) {
        if (entry.repo && entry.repo->path() == repoPath) {
            emit chosen(entry.repo, item->data(Qt::UserRole + 1).toString(), line, keep);
            break;
        }
    }
    accept();
}

bool FileSearch::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        const int step = key->key() == Qt::Key_Down ? 1 : key->key() == Qt::Key_Up ? -1
                       : key->key() == Qt::Key_PageDown ? 10 : key->key() == Qt::Key_PageUp ? -10 : 0;
        if (step && mList->count()) {
            mList->setCurrentRow(std::clamp(mList->currentRow() + step, 0, mList->count() - 1));
            return true;
        } else if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            choose(key->modifiers() & Qt::ControlModifier);
            return true;
        }
    }
    return QDialog::eventFilter(object, event);
}
