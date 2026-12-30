# RepoWatch

Shows what changes in several git repositories and worktrees while it happens, for example when coding agents work in them.
You see each change as it is made, search in all repositories at once, comment on lines and send the comments to an agent.
It never stages, commits or fetches anything. It also shows and edits Markdown, which is the only thing that it writes.

![The changes of two worktrees](doc/window.png)

## Get it

The packages on the [release page](../../releases/latest) are built from the latest `main`. The menu shows from which commit
and day yours is. On Linux make the AppImage executable and start it. **Add to the Application Menu** in its menu makes it
start like other programs. git has to be installed.

## Use it

Start it and choose **Add Folder** on the Home tab, or drop a folder on the window. Every control has a tooltip, and the ☰ menu
has all shortcuts.

![Home](doc/start.png)

![The menu with all shortcuts](doc/menu.png)

**Tabs.** Home (Ctrl+H) is where you start, and **+** (Ctrl+T) opens another tab from anywhere. Each set of repositories or folder has its own tab at the top, with its own
repositories, open files, position in them and comments. All of it is saved all the time, so that the next start goes on in the
last tab, where you were. Right-click a tab to rename it, which changes no file. When there is a newer program than the one that runs, a button restarts it, which keeps everything too.

**Text size.** Ctrl+scroll, Ctrl++ and Ctrl+- make all text larger or smaller at once, and Ctrl+0 makes it normal again. The size
is remembered.

**The list** at the left has the changed files of each repository, with what changed last first. Click a file to see its changes
or a repository to see all of them after each other. With **Follow** on it goes to the file that was just changed. That turns off
as soon as you select or scroll something. **Whole File** shows the file as it is, with marks at what changed.

Files that did not change for a day are put away below a line such as **3 older files**. Click it to see them. A file moves up
again as soon as it changes. The button with the sliders has how long that is, also **Never**, the order by latest change or name, and whether files that git does not
track are in the list.

**What it is compared with.** The button above the text has the branch that is checked out and what it is compared with, such as
**work since main**. Click it to compare with the last commit, which only shows what is not committed, with the branch that it came
from, or with any other branch, where the ones with the latest commits are first. Normally that shows what changed here since the
two branches were the same. **Also What Is New in the Other One** shows everything that is different between them now. Nothing is
checked out for it.

**Only one folder.** When a repository has many projects, click it to see all of its changes, and choose the folder with the button **All
Folders** above them. Or right-click a file and choose **Only** with its folder or one above it, also for one further down.
The list, all changes and the review then only have what is in that folder, and a line above the list says so until you close it.
The button above the text and the menu of the repository also have it, with all folders that have changes.

**Where it is.** The row above the text has the folder of what you see. Click it to open that folder, or right-click it to copy
the path.

**Files** that you click share one tab. Double-click or Ctrl+K keeps it open. Alt+Left goes back to where you were, also into
another repository.

**Search** with Ctrl+P. It finds files, lines and commits in all repositories of the tab, also what is not committed.
Letters can be left out (`mwin` finds `mainwindow.cpp`), words can be in any order and a mistake in a word is found when nothing
else is.

![Search](doc/search.png)

| In the search | |
|---|---|
| `heat .cpp src/` | Only in .cpp files below a folder src |
| `kettle.cpp:120` | A file at a line |
| `kettle heat` | A word from the name of a repository only searches in that one |
| Tab | Only one of the repositories |
| Alt+Right | The same line in another worktree |
| Enter, Ctrl+Enter | Open it, or open it in a tab that stays |
| Shift+Enter | Keep all of them in a list, and step through it with Alt+Down |

**Markdown** opens as a page in a tab of its own: from **Open File** on Home, by dropping it on the window, with
`repowatch page.md`, and with **Page** above a file in a repository. It looks as on GitHub, with tables, task lists, notes and
the colors of code, also of LispBM. Links between pages stay in the tab, and Alt+Left goes back. Ctrl+click opens another tab.
Pictures are only shown when they are on this computer, so that nobody is told what you read.

**Both** and **Edit** show the text of the page, and the page is up to date while you type. The spelling is checked in English a
moment after you stop typing. Right-click a word that is underlined to correct it or to add it to your dictionary. Nothing is
written before **Save** (Ctrl+S), but what is not saved is still there after a restart. When another program changes the file it
is loaded again, and you are asked first when you changed it too.

To open Markdown from the file manager, choose **Add to the Application Menu** in the menu on Linux and answer yes to the question
about it. The same place takes it out again. On Windows choose RepoWatch with **Open with** for a `.md` file.

![A page and its text](doc/page.png)

**Review** (Ctrl+R) lists the commits of a branch in place of the files, since it left the branch that it is compared with. Click a
commit to see its message and all that it changed, or open it in the list for its files. **All Changes** is everything together, also
what is not committed. Without such a branch the latest commits are there.

**Description** at the top is a page for the text of the pull request. It is saved while you type, in the `descriptions` folder of
the config folder and not in the repository, with one for each branch. **Copy** puts it in the clipboard for the website.

![The commits of a branch and the description of its pull request](doc/review.png)

**Pages with an agent.** **Ask** above a page or a description sends what you want changed to an agent, with the text that you
selected. The page is saved first. When the agent has written it, it is loaded again at the same place and what is new or different
is highlighted, until you edit it.

**Comments.** Select lines, or drag over the line numbers, and choose **Comment** or press Ctrl+M. The comments are collected at
the left, from as many files and repositories as you want, and stay at their lines when the file changes. **Send** gives all of
them to an agent, with the lines that they are about.

![An agent shows two places, and a comment is written](doc/agents.png)

**Agents.** Turn on **Agents** in a tab to let programs such as Claude Code and Codex see what is open there and show you places.
**Ask** sends what you write, with what is open or selected, to an agent that waits for it. **Copy for an Agent** puts the same in
the clipboard for any other one, with how it can connect. You paste it there yourself, which the dialog tells you. Both say what you look at: the repository, the branch, what it is
compared with, the file, the lines and the text that you selected.

**Pictures**, the camera beside it, lets them take pictures of this window too, so that you can say "this button looks wrong". It is off until
you turn it on, as a picture has everything in the window, also terminals and comments that you did not send. They only get one while this tab
is shown, and the line at the bottom left says when it was taken.

**Terminals.** The button at the bottom, or F12, slides them up on Linux and macOS, and hides them again. What runs in them goes
on while they are hidden, and the bottom line tells what that is. Each repository has one, **+** or Ctrl+Shift+T adds more, and
**One per Repository** closes the others. Which ones there are, their folders and the height are saved with the tab.

**Restart**, when there is a newer RepoWatch, keeps what runs in the terminals: Claude and all others go on in the new window, with what
they wrote. When you close the tab or RepoWatch the programs end too, after a question, so none of them stay behind.

**Claude Code and Codex** that ran when RepoWatch was closed, or when the computer was turned off, go on with their session the next time,
each in its own terminal. They start when you see that terminal, so that many of them do not take memory at once. When it is not known which
session it was, the latest one of the folder is used. When Claude Code moved a conversation to the background, that one goes on. It
does not end with the terminal or with RepoWatch, which tells you so when you close it.

**To start Claude Code or Codex** in one, click the star beside **+**, or right-click a repository and choose **Start Claude** or
**Start Codex**. It is told how to show you things in this window, and **Agents** is turned on for it, so you can ask it to show you
the changes in a folder or where something is. They have to be installed.

They run what other Linux terminals do, also Claude Code, Codex and editors such as vim. **Ask** can send to an agent that runs in
one: the text is written there, and you press Enter. Agents can write a command in a terminal too when **Agents** is on. It says who
wrote it, and it only runs when you press Enter, so read it first.

![A terminal below the changes](doc/terminal.png)

| In a terminal | |
|---|---|
| Ctrl+click | Open an address, or a file such as `src/kettle.cpp:120` |
| Ctrl+Shift+C, Ctrl+Shift+V | Copy and paste. The middle button of the mouse pastes what is selected |
| Shift+Page Up, Shift+Page Down | Back in what was written, up to 10 000 lines |
| Ctrl+Page Up, Ctrl+Page Down | The terminal before or after |
| Shift with the mouse | Select, when the program uses the mouse itself |

All other keys go to the program, so shortcuts such as Ctrl+P only work outside of the terminal.

**The log.** RepoWatch writes down what you search for, open and use, so that an agent can find out what to improve, such as a
search that had the wrong things first. There is one file for each time that it runs, in `~/.config/RepoWatch/logs/` on Linux,
`~/Library/Preferences/RepoWatch/logs/` on macOS and `%LOCALAPPDATA%\RepoWatch\logs\` on Windows. It has the names of files and
what you searched for, but not what you write to agents. Nothing is sent anywhere. Home shows how many logs there are and how
large they are, with a button to clear them and a switch to turn them off. At most 100 files and about 20 MB are kept.
`repowatch log` tells which searches did not have the right thing first.

## Repository sets

A Markdown file can describe repositories that belong together. RepoWatch opens all of them in one tab, and the same file tells
people and agents what is what:

```markdown
# The Kettle

- [firmware](../firmware): Runs in the kettle. C, with its tests in tests/
- [app](../app): The program for phones. Its protocol.cpp has to fit to protocol.c of the firmware
- [app-bluetooth](../app-bluetooth): A worktree of app for the new Bluetooth code

Everything else is for the reader. Build the firmware before the app.
```

- Each repository or worktree is a list item that **starts with a link to its folder**. The folder is relative to the file, or
  absolute. With spaces it is written as `[name](<my folder>)`.
- The text after the link says what it is.
- The first heading is the name of the tab. Other text, and links that are not at the start of a list item, are ignored.

Open the set with `repowatch kettle.md`, from Home or by dropping it on the window. Home lists the sets that you opened before and
those around the working folder. **Save as Repository Set** in the menu makes one of the repositories in a tab, and
**Edit** opens it as a page.

## For agents

This is what you need to set up RepoWatch for a user and to use it. `repowatch --help` has the same. When `repowatch` is not in
the path use the whole path of the program, such as `build/repowatch` here.

To make a repository set:

1. Find the repositories that belong together. `git -C <folder> worktree list` shows the worktrees of one.
2. Write a `.md` file as above, one list item for each, beside the repositories or in the one that the others belong to. Say in
   the text after each link what it is and how it depends on the others. Do not guess that, read their README files.
3. Run `repowatch check <file>.md`. It says for each one whether it was found, and ends with an error when something is wrong.
4. Run `repowatch <file>.md` in the background, or tell the user to. It opens the window, or a new tab when it is open.

To work with the user, who has to turn on **Agents** in the tab first:

```
repowatch status                 What the user sees: file, lines, selection and repositories
repowatch show src/net.cpp:120-134 --note "The retry is here" src/net.h:20 --note "The limit"
repowatch show src               The changes in this folder, and only those. With . all of the repository again
repowatch screenshot             A picture of the window, when the user means something that they see
repowatch type "make test"       Writes a command in a terminal, in the folder that you are in. The user reads it and presses Enter
repowatch wait                   Ends when the user sends something, and prints it
```

- Run them in the repository that you work in. They go to the tab that has it.
- Use `show` when the user asks where something is. Name several places in the order in which they are best read.
- Run `wait` in the background, do what it prints, and run it again.
- `screenshot` prints the name of a file, which you can remove when you have seen it. The user has to turn on **Pictures** for it.
- When a command says that agents are not allowed or that it can not be reached, go on without the window.

To improve the search of RepoWatch itself, start with `repowatch log`.

The commands talk to the window over a local socket that only the same user can open. They can change what the window shows, but
not files or repositories, and they can not run anything. A command from `type` is only written at the prompt of a terminal that nobody
used yet, and RepoWatch refuses one with more than a line or with characters that can not be seen. `repowatch page.md` opens a page for the user to read.

## Build it

It needs Qt 6.5 or later, CMake 3.21 or later, a compiler for C++20 and git.

```
QT_DIR=/opt/Qt/6.12.0/gcc_64 scripts/build.sh --test
build/repowatch
```

`scripts/package_linux.sh`, `package_windows.sh` and `package_macos.sh` make the packages in `dist/`, and
`scripts/docker_linux.sh` does it for Linux in a container, so that the package also runs on older systems. GitHub builds all
three for each commit on `main` and replaces the latest release, see `.github/workflows/build.yml`.

The tests make their own repositories in temporary folders. The pictures above are made with
`QT_QPA_PLATFORM=offscreen build/picture doc`.

## How it works

On Linux inotify tells when something is written in the folders that git does not ignore, and then `git status` and `git diff` are
run on another thread. There is also a check once a minute and when the window is activated. Where folders can not be watched, as
on other systems, it checks every three seconds. Nothing is done while the window is minimized.

git is run so that it does not lock or write the index. Besides `GIT_OPTIONAL_LOCKS=0` that takes `diff.autoRefreshIndex=false`,
as `git diff` otherwise writes the index anyway.

Markdown is read by [md4c](https://github.com/mity/md4c), which follows CommonMark and GitHub. `markdown/` makes pages of it, and
`spelling/` is the spelling check of VESC Tool. They need little or nothing of the rest, so that VESC Tool can use what is made better here.

The terminal is drawn by RepoWatch from what [libvterm](https://www.leonerd.org.uk/code/libvterm/) 0.3.3 makes of the control
sequences. It is in `terminal/libvterm`, with some additions that are marked with RepoWatch there.

Very long diffs are cut: 50 000 lines for one file, 2000 for each file when all are shown, and the 2000 files that changed last.

## License

GPL version 3 or later, see [LICENSE](LICENSE). The fonts Roboto and Roboto Mono are under the Apache License 2.0, md4c and
libvterm are under the MIT license, and Qt under the LGPL version 3. The words for the spelling check are from SCOWL, see
[COPYRIGHT](spelling/COPYRIGHT).
