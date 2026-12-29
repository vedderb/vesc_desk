# RepoWatch

Shows the changes in several git repositories and worktrees in one window while they are made, for example by one or more
coding agents. It only reads and never changes a repository.

![The window](doc/window.png)

- The list has the changed files of each repository, with what changed last first. The dot is at the last change of all.
  Files that changed less than a minute ago are bold.
- Select a file to see its changes, or a repository to see all of its changes after each other, sorted by name.
- With **Follow** on it goes to the file that was just changed. It turns off as soon as you select or scroll something, and
  then the view stays where it is.
- **Whole Branch** shows everything since the branch left its base, also what is committed. The base is the closest of
  `main` and `master`, here and on the remotes, and another one can be chosen. **Uncommitted Changes** is what differs from
  the last commit. New files that git does not track yet are always shown, and ignored ones are not.
- Add folders with the button, by dropping them on the window or on the command line. Other worktrees of the repository are
  offered. A folder that has repositories in it works too. Right-click a repository to move or remove it.

## Build

It needs Qt 6.5 or later, CMake 3.21 or later and git.

```
cmake -S . -B build -DCMAKE_PREFIX_PATH=/opt/Qt/6.12.0/gcc_64
cmake --build build -j4
build/repowatch [folders...]
```

The tests make their own repositories in temporary folders: `cd build && ctest -j3`. The picture above is made with
`QT_QPA_PLATFORM=offscreen build/picture doc/window.png`.

## How it works

On Linux inotify tells when something is written in the folders that git does not ignore. Changes are collected for 150 ms
and then `git status` and `git diff` are run on another thread. There is also a check once a minute and when the window is
activated. When the folders can not be watched, as on other systems or when there are too many, it checks every three
seconds. Only Linux has been tested. Nothing is done while the window is minimized.

git is run so that it does not lock or write the index. Besides `GIT_OPTIONAL_LOCKS=0` that takes
`diff.autoRefreshIndex=false`, as `git diff` otherwise writes the index anyway.

Very long diffs are cut: 50 000 lines for one file, 2000 for each file when all are shown, and the 2000 files that changed
last. With three worktrees of up to 2000 files it uses about 65 MB of memory and 0.1 % of one processor core when nothing
changes. An update takes about 30 ms of processor time.
