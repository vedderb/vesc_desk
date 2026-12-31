# RepoWatch

A desktop program that shows what changes in several git repositories and worktrees while it happens, for example when coding
agents work in them.

![The changes of two worktrees](doc/window.png)

- **All changes live**, from as many repositories and worktrees as you want, with what changed last first
- **All other files** too, in their folders, to see a change together with what is around it
- **One search** for files, lines and commits in all of them
- **The log** of a repository, a branch or one file, with a filter and lines for branches and merges
- **Review** of the commits on a branch, with a page for the text of the pull request
- **Comments on lines** that are collected and sent to an agent together
- **Agents can show you places**: ask Claude Code or Codex where something is, and the window goes there
- **A chat with Claude Code** beside the changes, where you see what it does and answer its questions
- **Terminals** below them, where agents go on with their session after a restart
- **Markdown** pages and an editor, with tables, code in color and a spelling check

It never stages, commits or fetches anything. In your folders it only writes the Markdown and the repository sets that you save.

RepoWatch is new and mostly used on Linux. There are packages for Windows and macOS too, but without terminals and chats on
Windows, and hardly tested. Please open an issue when something does not work.

## Get it

Take the package for your system from the [release page](../../releases/latest). They are built from the latest `main`, and the
☰ menu shows from which commit and day yours is.

- **Linux:** make `RepoWatch-x86_64.AppImage` executable and start it. **Add to the Application Menu** in the ☰ menu makes it start
  like other programs.
- **Windows:** unpack `RepoWatch-win64.zip` and start `repowatch.exe`.
- **macOS:** open `RepoWatch-macos.dmg`. It is not signed, so macOS asks before it opens it the first time.

Or [build it](#build-it) yourself.

### Install and log in

Only git is always needed. **Install and Log In** on the Home tab and in the ☰ menu shows which of the others you have, with the command
for each one that is missing. **In a Terminal** writes it in a terminal, where it runs when you press Enter.

![Which programs are installed, and the commands for the others](doc/install.png)

| For | You need | On Linux |
|---|---|---|
| Everything | git 2.31 or later | `sudo apt install git` |
| Claude in a terminal | Claude Code | `curl -fsSL https://claude.ai/install.sh \| bash` |
| The chat with Claude | [claude-agent-acp](https://github.com/agentclientprotocol/claude-agent-acp/releases), which has a Claude Code with it | Unpack its archive to `~/.local/share/repowatch/agents/` |
| Codex in a terminal | [Codex](https://github.com/openai/codex) | `curl -fsSL https://chatgpt.com/codex/install.sh \| sh` |
| The chat with Codex | [codex-acp](https://github.com/agentclientprotocol/codex-acp), which needs Node.js | `npm install -g @agentclientprotocol/codex-acp` |
| Opening another computer | SSH, and its server on the work computer | `sudo apt install openssh-server` |
| [Windows of its programs](#programs-with-windows) | Xpra 6 or later on both | The command in the window |

**To log in to Claude**, click **Log In** where the chat or that window says that you are not logged in, or run `claude auth login` in a
terminal. It opens a page in the browser, or shows the address of it, which you can open on any computer. When the page gives you a code,
paste that in the terminal. The login is kept by Claude Code and is the same for the terminals and the chat. For Codex it is `codex login`.
RepoWatch does not see your login.

### Updates

The packages from the release page look there once a day for a newer one, and a button at the top right says when there is one. On Linux
**Update** downloads it, checks that it arrived whole and that it starts, and replaces the AppImage. You restart it when you want to. On
Windows and macOS the button opens the page. Nothing about you or your repositories is sent for that, but GitHub sees the address of your
network as for each download. **Look for Updates** in the ☰ menu turns it off. A program that you built yourself never looks for one.

## Start

Choose **Add Folder** on the Home tab, or drop a folder on the window. It can be one repository or a folder with several.
Click a file in the list to see its changes. Every control has a tooltip, and the ☰ menu has all shortcuts.

| ![Home](doc/start.png) | ![The menu with all shortcuts](doc/menu.png) |
|---|---|

## The parts of the window

### Tabs

Home (Ctrl+H) is where you start, and **+** (Ctrl+T) opens another tab. Each set of repositories has its own tab, with its open
files, the position in them, its comments and its terminals. All of it is saved all the time, so the next start goes on where you
were. Right-click a tab to rename it, and drag it to another place. **Save a Copy** in the ☰ menu makes a file of it, which starts
without agents and terminals when it is opened again.

When the program was replaced by a newer one, a button at the top right restarts it, which keeps everything too.

Ctrl+scroll, Ctrl++ and Ctrl+- make all text larger or smaller, and Ctrl+0 makes it normal again.

### Changes

The list at the left has the changed files of each repository, with what changed last first. Click a file to see its changes, or
a repository to see all of them after each other. With **Follow** on, it goes to the file that was just changed, until you
select or scroll something yourself. **Whole File** shows the file as it is, with marks at what changed.

To see a bit more around a change, click the arrows beside the numbers where lines are left out. Each click shows ten more, and the
text that you read stays where it is.

Files that did not change for a day are put away below a line such as **3 older files**. Click it to see them. The button with the
sliders has how long that is, the order, whether files that git does not track are in the list, and
[what everything is compared with](#what-it-is-compared-with).

Files that you click share one tab. Double-click or Ctrl+K keeps it open. Alt+Left goes back to where you were, also in another
repository. The row above the text has the folder of the file: click it to open the folder, or right-click it to copy the path.

Files that another program is for, such as those of KiCad, have its icon in the lists. Click the icon to open the file with it.
**Open in** in the right-click menu does the same.

### Files

**Files** (Ctrl+O) has everything in the repositories in its folders, also what did not change. It goes to the file that is
open, so it shows what is beside a change, and **Show in Files** in the right-click menu of the other lists does the same. Click
a folder to open it, or a file to read all of it, with marks at what changed. Folders and files with changes have the number of
lines beside them.

What git ignores is not there. Submodules are repositories of their own, so add the folder of one to see what is in it.

![All files of a repository](doc/files.png)

### Side by side

The button above the text, before **Ask**, shows the text as it was before at the left and as it is now at the right. It works for
the changes, for a whole file and for commits, and there are two styles:

- **Joined with Bands**: each side is as it is, and bands between them show what became what. More fits on the screen.
- **Lines Beside Each Other**: there are empty lines where only the other side has something.

A Markdown file can also be **Beside Its Page**: the text at the left, the page that it makes at the right, and bands from each
change to the paragraph, list item or table that it is in. Both scroll together.

![A Markdown file beside its page](doc/beside-page.png)

Ctrl+Shift+D switches between one text and the style that was used last. Markdown files have a choice of their own. A file that is
new, or that did not change, has only one side.

The strip at the right has all of the text in it, with red for what was removed and green for what is new. Click in it to go
there. It is there without the two sides too.

![A whole file side by side](doc/sides.png)

Long lines go on below in Markdown, where a paragraph often is one line. Code is not wrapped, and neither are the changes of
several files when some of them are something else than Markdown.

### Pictures

A picture that changed is shown as it was at the left, in red, and as it is now at the right, in green. Above each are its format,
its size in pixels and in the file, and how much smaller or larger the file got. Both have the same scale. A new picture, or one
that was removed, is alone.

SVG is shown as a picture too. **Picture** above it switches to its text, for when the lines that changed matter.

![A drawing before and after a change](doc/drawing.png)

### What it is compared with

The list has the branch that is checked out beside the name of each repository, and what it is compared with, such as **since
main**. That is chosen with the button with the sliders above the list, for the repository that you look at:

- its last commit, which only shows what is not committed,
- the branch that it came from,
- or any other branch, with those that have the latest commits first.

It shows what changed here since the two branches were the same. **Also What Is New in the Other One** shows everything that is
different between them. Nothing is checked out for it.

### Only one folder

When a repository has many projects, click it to see all of its changes and choose the folder with the button **All Folders**
above them. You can also right-click a file and choose **Only** with one of its folders. The four lists and the changes then
only have what is in that folder, and a line above the list says so until you close it.

### Search

Ctrl+P finds files, lines and commits in all repositories of the tab, also what is not committed. Letters can be left out (`mwin`
finds `mainwindow.cpp`), words can be in any order, and a mistake in a word is found when nothing else is.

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

### Review

Ctrl+R lists the commits of a branch in place of the files, since it left the branch that it is compared with. Click a commit to
see its message and all that it changed, or open it in the list for its files. **All Changes** is everything together, also what
is not committed.

**Description** at the top is a page for the text of the pull request. It is saved while you type, one for each branch, in the
config folder and not in the repository. **Copy** puts it in the clipboard for the website.

![The commits of a branch and the description of its pull request](doc/review.png)

### Log

**Log** (Ctrl+G) lists all commits of a repository, with the names of branches and tags, and lines that show how branches split and
merge. Click a commit to see its message and all that it changed, or open it in the list for its files. Above the list you choose
the repository and the branch, which does not check it out, or all branches together. The filter finds words in the message, the
author, the hash and the names while you type.

**Log of This File** and **Log of This Folder** in the right-click menu of all lists show only the commits that changed it, for a
file also those from when it had another name.

The button on a commit shows its **whole message** in a dialog, with buttons to copy the message or the hash. The dialog can stay open,
and shows the message of each commit that you click then.

![The log of a repository](doc/log.png)

![The message of a commit](doc/message.png)

### Markdown

Markdown opens as a page in a tab of its own: from **Open File** on Home, by dropping it on the window, with `repowatch page.md`, or
with **Page** above a file in a repository. It looks as on GitHub, with tables, task lists, notes and the colors of code, also of
LispBM. Pictures are only shown when they are on this computer, so that nobody is told what you read.

**Both** and **Edit** show the text of the page. The spelling is checked in English a moment after you stop typing. Right-click a
word that is underlined to correct it or to add it to your dictionary. Nothing is written before **Save** (Ctrl+S), but what is not
saved is still there after a restart. When another program changes the file it is loaded again, and you are asked first when you
changed it too.

To open Markdown from the file manager on Linux, choose **Add to the Application Menu** in the ☰ menu and answer yes to the question
about it. The same place takes it out again. On Windows choose RepoWatch with **Open with** for a `.md` file.

![A page and its text](doc/page.png)

### Comments and agents

Select lines, or drag over the line numbers, and press Ctrl+M or **Comment**. The comments are collected at the left, from as many
files and repositories as you want, and stay at their lines when the file changes. **Send** gives all of them to an agent, with the
lines that they are about.

![An agent shows two places, and a comment is written](doc/agents.png)

- **Agents** lets programs such as Claude Code and Codex see what is open in this tab, and show you places in it.
- **Ask** sends what you write to an agent, together with what you look at: the repository, the branch, what it is compared with, the
  file and the lines that you selected. **Copy for an Agent** puts the same in the clipboard, for one that is not connected.
  Above a page it sends what you want changed there. When the agent has written it, what is new or different is highlighted.
- **Pictures**, the camera, lets agents take pictures of this window too, so that you can say "this button looks wrong". A picture
  has everything in the window, also the terminals and comments that you did not send, so it is off until you turn it on. The line
  at the bottom left says when one was taken.

### Chat with an agent

**Chat** at the bottom, or Shift+F12, starts a chat with Claude in the repository that you look at, and later shows and hides the
panel with the chats. You can also right-click a repository. What Claude writes, each step that it takes and the changes that it
makes come below each other while it works. The panel is at the right side, and the button in its corner puts it below,
beside the terminals. Drag the line between the two to divide the width. One that is dragged to the edge is hidden until you
click its button.

![Claude asks before it changes a file](doc/chat.png)

- **Its questions** have buttons, with the change or the command that they are about. RepoWatch never answers for you. The button
  with the mode, such as **Manual**, has what it does without asking, and Claude Code starts with the mode in its settings.
- **Paste or drop** pictures and files to send them along. `/` lists the commands. Enter sends, and what you write while it works
  is sent when it is done. Esc stops it. While the panel is hidden the button **Chat** tells when it asks you something.
- **What you look at** is known to it when it needs that, so "why is this so slow?" works for the lines that you selected.
- **Earlier conversations** in the same folder are listed in a new chat, also those from the terminal. Do not go on with one that is
  still open somewhere else.
- **After a restart** the conversation is there again. What it was doing is stopped, so RepoWatch asks before that.

The chat uses the Claude Code that you have, with its login and settings, through the
[Agent Client Protocol](https://agentclientprotocol.com). When something is missing for that it says so, with a button that
[installs it or logs in](#install-and-log-in), also when the chat runs on another computer.

**Chat with Codex** works the same way, but nobody has tried it yet.

### Terminals

The button at the bottom, or F12, slides them up on Linux and macOS, and hides them again. What runs in them goes on while they are
hidden. Each repository has one, **+** or Ctrl+Shift+T adds more, and **One per Repository** closes them again. Chats stay.

![A terminal below the changes](doc/terminal.png)

- **To start Claude Code or Codex** in one, click the star beside **+**, or right-click a repository. It is told how to show you
  things in this window, and **Agents** is turned on for it. When it is not installed, you get the command that does that.
- **After a restart** of RepoWatch everything in the terminals goes on. When you close the tab or RepoWatch the programs end, after a
  question. As in other terminals, those that were started with `nohup` do not.
- **Claude Code and Codex** that ran when RepoWatch was closed, or when the computer was turned off, go on with their session when
  you see their terminal again. When it is not known which session it was, the latest one of the folder is used. This only works
  on Linux.
- **A conversation that Claude Code moved to the background** goes on too. It does not end with the terminal or with RepoWatch, which
  tells you so when you close it.
- **Agents can write a command** at the prompt when **Agents** is on. It says who wrote it, and it only runs when you press Enter, so
  read it first.

| In a terminal | |
|---|---|
| Ctrl+click | Open an address, or a file such as `src/kettle.cpp:120` |
| Ctrl+Shift+C, Ctrl+Shift+V | Copy and paste. The middle button of the mouse pastes what is selected |
| Shift+Page Up, Shift+Page Down | Back in what was written, up to 10 000 lines |
| Ctrl+Page Up, Ctrl+Page Down | The terminal before or after |
| Shift with the mouse | Select, when the program uses the mouse itself |

All other keys go to the program, so shortcuts such as Ctrl+P only work outside of the terminal.

### Another computer

Go on with what is open on your work computer from another one, such as a laptop on the sofa. RepoWatch has to be open on both, and
the work computer needs Linux and an SSH server that you can log in to (`sudo apt install openssh-server`).

1. On the work computer, turn on **Other computers** at the bottom of its Home tab. It is off until you do that.
2. On the other one, click **Another Computer** on the Home tab or in the **+** menu, and write its address for SSH, such as
   `name@192.168.1.20` or a name from `~/.ssh/config`.

With **Show in Network** on the work computer the other one lists it on its Home tab after a few seconds, and a click opens it. For that
the names of the computer and of your user are sent to all computers in the network, but no names of repositories. It is off each time
that RepoWatch starts. Anybody in the network can send such a name, so look at the question of SSH the first time that you open one.

The computers that you used before are on the Home tab too, also when they do not show themselves. A green dot means that RepoWatch is
open there, a green ring that the computer is on, and a gray one that it does not answer. While Home is in front they are asked over
SSH about once a minute. That logs in only where your key was enough the last time, and otherwise just sees that SSH answers, so
nothing asks you for a password. Remove one with a right-click.

![The repositories, a chat and a terminal of another computer](doc/computer.png)

- **Everything is on the work computer**: the repositories, git, the terminals and the agents. The other one only shows them.
- **Both windows show the same**: open files and where they are scrolled to, the lists, what is compared, comments, places and chats.
  What you do in one is in the other one right after that. Each has its own tab in front, and its own sizes and zoom.
- **The tabs of the work computer** are in a row at the top, and are closed, moved, named and added in both windows. The **+** beside
  them and the **Add…** button above the repositories show the folders on the work computer. It asks before closing a tab stops something
  that runs there.
- **Markdown pages** can be read and written in both windows, also what is not saved yet. Each has its own view of it, such as only the
  text or both. Only the work computer reads and saves the file, and tells both when it was changed there.
- **Chats go on in either window.** You can write, answer questions, start and close them in both, and begin a message in one and
  finish it in the other. Files and pictures that you add on the other computer are copied to the work computer, 32 MB for each
  message, and are removed there when RepoWatch is closed.
- **The two bars on its tab** are the processor and the memory of the work computer, and a bar is yellow from 90 %. Click
  them for the last minutes, each core and the programs that take the most, which is updated while it is open.
- **With a key it just connects.** Otherwise SSH asks for your password in the tab. RepoWatch does not keep it.
- **It is the same terminal in both windows**, and everything runs on the work computer. A terminal can only have one size, which is
  that of the window you typed in last. In the other one there is empty space beside it, or a part of it can not be seen.
- **Updating one is enough.** When one of the two is newer, the tab has the button **Update Here** or **Update There**. After a question
  the newer AppImage is copied over SSH and replaces the other one when it starts. RepoWatch on the work computer then starts again as soon
  as no chat is working, and what runs in its terminals goes on. Here you restart it yourself. This is only for AppImages on Linux.
- **When the connection is lost** the programs go on. All of it is gray until it is back, and then shows what is open on the work
  computer and what was written meanwhile. What you sent to an agent just before arrives then, and only once.
- **Agents are kept out.** Only a RepoWatch that the SSH server of the computer started is let in, so that nothing but you presses
  Enter. That is for agents that use the commands of RepoWatch. It does not stop a program that runs as you and wants to get around
  it, for example one that can log in with SSH itself, as that one can change your files and run what it wants anyway.

Not from the other computer yet: the description of a pull request.

#### Programs with windows

Start a program in a terminal on the other computer, such as `vesc_tool`, and its window opens there. The program runs on the work
computer, with the files and the USB devices of that one, and only its windows are on the other one. You can move them between
your screens and copy and paste as with all others, and the name of the computer is in the title.

A click on the icon of a file, such as that of a KiCad project, does the same with the program that the work computer has for it. Each
of its windows, such as the board and the 3D viewer, is one of its own that you can place where you want.

This is done with [Xpra](https://xpra.org), which has to be installed on both computers. When it is missing on one of them, there is a
button with a window beside the terminals that says where, and has the command that installs it. The package also turns on a service
that can be reached from the network. RepoWatch does not need it, so the command turns that off first.

- **The terminals open programs where you are.** A small window in the tab of a terminal says that it does. When you open the terminals
  on the other computer, those that were opened on the work computer are cleared and get a new shell in the same folder for that.
  One where something runs, or where a command is half written, stays as it is until that is done. **One per Repository** does it at
  once, and asks before it ends a program.
- **The windows follow you.** They are on the computer where you typed in such a terminal last, also when you come back to the work
  computer. They all move together.
- **Their text is as large as on this computer.** The menu in the upper left corner has other sizes, in **Text Size in Programs**.
  Many programs only look at that when they start, so start them again after a change.
- **The programs go on** when the connection is lost and when RepoWatch is restarted, and their windows come back after that. When
  RepoWatch is closed on the work computer they are closed with it, after a question with the titles of the windows.
- **Some programs only run once**, such as Nautilus and most browsers. When one is open on the work computer already, the new window
  opens there. `dbus-run-session nautilus` starts one of its own.
- **Graphics are drawn by the processor** of the work computer. That is fine for VESC Tool and for a small board in KiCad,
  where the 3D viewer is slower, but not for games or large 3D models.
- **Memory:** about 350 MB on the work computer and 250 MB on the other one while it is used. Within a minute after the last
  program and terminal that use it are closed, that is given back.

### The log

RepoWatch writes down what you search for, open and use, so that an agent can find out what to improve, such as a search that had
the wrong things first. **Nothing is sent anywhere.** It has the names of files and what you searched for, but not what you write to
agents. Home shows how large it is, with a button to clear it and a switch to turn it off.

There is one file for each time that it runs, at most 100 files and about 20 MB, in `~/.config/RepoWatch/logs/` on Linux,
`~/Library/Preferences/RepoWatch/logs/` on macOS and `%LOCALAPPDATA%\RepoWatch\logs\` on Windows. `repowatch log` tells which
searches did not have the right thing first.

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
not files or repositories, and they can not run anything. A command from `type` is only written at the prompt of a terminal that
nobody used yet, and RepoWatch refuses one with more than a line or with characters that can not be seen. `repowatch page.md`
opens a page for the user to read.

## Build it

It needs Qt 6.8 or later, CMake 3.21 or later, a compiler for C++20 and git.

```
QT_DIR=/opt/Qt/6.12.0/gcc_64 scripts/build.sh --test
build/repowatch
```

`scripts/package_linux.sh`, `package_windows.sh` and `package_macos.sh` make the packages in `dist/`, and
`scripts/docker_linux.sh` does it for Linux in a container, so that the package also runs on older systems. GitHub builds all
three for each commit on `main` and replaces the latest release, see `.github/workflows/build.yml`.

The tests make their own repositories in temporary folders. `QT_QPA_PLATFORM=offscreen build/picture <folder>` makes pictures of
everything, and some of them are the ones above.

## How it works

On Linux inotify tells when something is written in the folders that git does not ignore, and then `git status` and `git diff` are
run on another thread. There is also a check once a minute and when the window is activated. Where folders can not be watched, as
on other systems, it checks every three seconds. Nothing is done while the window is minimized.

git is run so that it does not lock or write the index. Besides `GIT_OPTIONAL_LOCKS=0` that takes `diff.autoRefreshIndex=false`,
as `git diff` otherwise writes the index anyway. A repository can have programs in its own configuration, such as filters, and
those are not started, so that you can look at one that you do not trust. Filters in your global configuration and Git LFS are.
Submodules are an exception: git does start the filters in the configuration of those.

Markdown is read by [md4c](https://github.com/mity/md4c), which follows CommonMark and GitHub. `markdown/` makes pages of it, and
`spelling/` is the spelling check of [VESC Tool](https://github.com/vedderb/vesc_tool). They need little or nothing of the rest, so
that VESC Tool can use what is made better here.

The terminal is drawn by RepoWatch from what [libvterm](https://www.leonerd.org.uk/code/libvterm/) 0.3.3 makes of the control
sequences. It is in `terminal/libvterm`, with some additions that are marked with RepoWatch there.

For another computer, SSH runs `repowatch link` there, which only connects its input and output to the local socket that also the
commands of agents use. No port is opened. The bytes that a program writes go to both windows. One that can not follow gets how the
terminal looks instead, so the program never waits for it. Repositories are only read on the computer where they are: the other window
asks for each diff, list, folder and search. Large answers are sent in small parts, so that keys do not wait for them.

Very long diffs are cut: 50 000 lines for one file, 2000 for each file when all are shown, and the 2000 files that changed last.

## License

GPL version 3 or later, see [LICENSE](LICENSE). The fonts Roboto and Roboto Mono are under the Apache License 2.0, md4c and
libvterm are under the MIT license, and Qt under the LGPL version 3. The words for the spelling check are from SCOWL, see
[COPYRIGHT](spelling/COPYRIGHT).
