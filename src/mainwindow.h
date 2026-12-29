#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "repomodel.h"
#include "viewer.h"
#include <QElapsedTimer>
#include <QMainWindow>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>

class QCheckBox;
class QMenu;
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
    Viewer *viewer() const { return mViewer; }

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct Offer { QString path, note; };

    void makeMenu();
    void load();
    void save();
    void offerRepos(const QString &text, const QList<Offer> &offers);
    void removeRepo(Repo *repo);
    void repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest);
    void selectInTree(Repo *repo, const QString &path, bool scroll);
    void selectCurrent(); // What the viewer shows
    void showContextMenu(const QPoint &pos);
    void userMoved(); // The view stays where the user went
    void goToNewest(bool onlyWhenAllAreRead);
    void followTo(Repo *repo, const QString &path);
    void searchFile();
    void changeFile(int step); // To the next one in the list

    QSettings mSettings;
    RepoModel mModel;
    QThreadPool mStatePool;
    QThreadPool mAddPool;
    QTimer mAgeTimer;
    QElapsedTimer mSinceRefresh;
    bool mLoading = true;
    bool mUpdatingTree = false; // The selection does not come from the user
    QList<QPair<QString, QString>> mTabsToOpen; // Repository and file, from the last time

    QSplitter *mSplitter;
    QTreeView *mTree;
    QCheckBox *mFollow;
    QMenu *mMenu;
    Viewer *mViewer;

    QTimer mFollowTimer; // Runs for a moment after each jump, so that two agents do not make it flicker
    QPointer<Repo> mFollowRepo; // Where to go when it is done
    QString mFollowPath;
};

#endif // MAINWINDOW_H
