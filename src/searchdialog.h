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

#ifndef SEARCHDIALOG_H
#define SEARCHDIALOG_H

#include "repo.h"
#include "search.h"
#include "viewer.h"
#include <QDialog>
#include <QElapsedTimer>
#include <QThreadPool>
#include <QTimer>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTabBar;

// Searches all repositories at once: names of files and repositories, the text in the files and the commits. The same
// line in several worktrees is one row, which shows where it is in each of them.
class SearchDialog : public QDialog
{
    Q_OBJECT

public:
    SearchDialog(const QList<Repo *> &repos, const Repo *current, const QString &text, QWidget *parent = nullptr);
    ~SearchDialog() override;

    // What a row shows
    struct Row {
        struct Place { int repo; int line; };
        SearchHit hit;
        QList<Place> places; // The first one is opened
        int chosen = 0;
        QString key; // The same for the same row after another search
    };
    const QList<Row> &rows() const { return mRows; }
    const QList<QPointer<Repo>> &repos() const { return mRepos; }

signals:
    void chosen(const Location &location, bool keep);
    void listed(const QString &title, const QList<Location> &locations);
    void textChanged(const QString &text);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Source { // What is known about one repository
        QStringList files;
        QHash<QString, qint64> changed;
        QList<CommitInfo> commits;
        QList<SearchHit> named, lines; // Hits for the text that is there now
    };

    void start(); // The text is another one
    void searchNames(bool allowMistake); // In the lists of files and commits of all repositories
    void searchNames(int source, bool allowMistake);
    void searchText(bool allowMistake);
    void update();
    void showDetails();
    SearchQuery queryFor(int repo) const;
    Location location(const Row &row) const;
    void choose(bool keep);
    void log(const QString &result, int row = -1); // How it went, once for each text
    void list();

    QList<QPointer<Repo>> mRepos;
    QList<Source> mSources;
    int mCurrentRepo = -1; // It is the first choice when something is in several of them
    QList<Row> mRows;

    QLineEdit *mText;
    QTabBar *mTabs; // All of them, and each one with how much is there
    QListWidget *mList;
    QLabel *mDetails;
    QPushButton *mAsList;

    QThreadPool mPool;
    CancelFlag mCancel; // Of the search for the text that is there now
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    int mSearch = 0; // Counts up with each one
    int mRunning = 0;
    QElapsedTimer mSinceShown; // Of the hits for this text
    bool mLogged = false;
    QString mLoggedText; // That the hits are for
    bool mMoved = false; // The user went to another row
    QTimer mTimer; // Until they stop typing for a moment
};

#endif // SEARCHDIALOG_H
