#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "diff.h"
#include "repomodel.h"
#include <QElapsedTimer>
#include <QMainWindow>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>

class DiffView;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSplitter;
class QTreeView;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(const QString &settingsFile = QString(), QWidget *parent = nullptr);
    ~MainWindow() override;

    // Adds the repositories that the folders are in. Other worktrees of them are offered in a dialog.
    void addFolders(const QStringList &folders, bool offerMore = true);
    Repo *addRepo(const QString &path, bool wholeBranch = true, const QString &base = QString(), bool expanded = true);

    void showChanges(Repo *repo, const QString &path); // Without a path those of all files
    void setFollow(bool follow);
    bool follow() const;
    const RepoModel *model() const { return &mModel; }

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct Offer { QString path, note; };

    void load();
    void save();
    void offerRepos(const QString &text, const QList<Offer> &offers);
    void removeRepo(Repo *repo);
    void repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest);
    void selectInTree(Repo *repo, const QString &path, bool scroll);
    void updateHeader();
    void showMenu(const QPoint &pos);
    void showBases();
    void userMoved(); // The view stays where the user went
    void goToNewest(bool onlyWhenAllAreRead);
    void followTo(Repo *repo, const QString &path);
    void startDiff();
    void diffDone(int target, const Diff &diff);

    QSettings mSettings;
    RepoModel mModel;
    QThreadPool mStatePool;
    QThreadPool mDiffPool;
    QTimer mAgeTimer;
    QElapsedTimer mSinceRefresh;
    bool mLoading = true;
    bool mUpdatingTree = false; // The selection does not come from the user

    QSplitter *mSplitter;
    QTreeView *mTree;
    QCheckBox *mFollow;
    QLabel *mTitle;
    QComboBox *mCompare;
    QPushButton *mBase;
    DiffView *mView;

    // What is shown on the right
    Repo *mRepo = nullptr;
    QString mPath; // Empty for all changes of the repository
    FileChange mShownFile; // As it was when its diff was read
    QString mShownAgainst;
    int mTarget = 0; // Counts up each time something else is shown
    int mTargetInView = -1; // The one that the diff in the view belongs to
    int mRunningTarget = -1; // The one that is being read
    CancelFlag mDiffCancel;
    bool mDiffRunning = false;
    bool mDiffAgain = false;
    QTimer mSlowDiff;

    // Following
    QTimer mFollowTimer; // Runs for a moment after each jump, so that two agents do not make it flicker
    Repo *mFollowRepo = nullptr; // Where to go when it is done
    QString mFollowPath;
    bool mScrollToChange = false;
    QString mScrollToFile;
};

#endif // MAINWINDOW_H
