# VESC Desk

A desktop program that shows what changes in several git repositories and worktrees while it happens, for example when coding
agents work in them.

It is made for working on [VESC Tool](https://github.com/vedderb/vesc_tool) and the [VESC firmware](https://github.com/vedderb/bldc),
which gave it the name, but it works with any git repositories.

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

**Where all of this is saved, and how it moves**, is in [State and data](#state-and-data).

VESC Desk is new and mostly used on Linux. There are packages for Windows and macOS too, but without terminals and chats on
Windows, and hardly tested. Please open an issue when something does not work.

## How it was made

Almost all of this was written by agents, and I have not reviewed much of the code. In that way it is an experiment for me: I decide what
it does and how it works, use it for my own work, and see how far that goes. It has many tests, but do not take it as code that I stand
behind line by line. Think about that before you trust it with something important, and read [Who can get in](#who-can-get-in) before you
let another computer use it.

That is different from the [VESC firmware](https://github.com/vedderb/bldc) and [VESC Tool](https://github.com/vedderb/vesc_tool). I will
probably use agents a lot there too, but in those it matters much more to me that I understand the code. [The rules](agents/AGENTS.md)
here are mainly for them. VESC Desk follows them as well, but it is built around agents, and I count on those to maintain it for now.

It is also not that important. I have not spent much time on it, and as fast as software changes now I expect it to be obsolete relatively
soon. What should last is around it: the rules, the way of working, and the files that it [leaves with
you](#state-and-data).

## Why it is like this

This is mainly a tool for me, to adapt my way of working to using agents.

- **I want to see exactly what is changed**, also when changes happen across many files and repositories. Many of the functions come
  from how I work: I start on something, realize that it depends on other things, do those first and then return. So there are often
  unfinished changes in several repositories at once.
- **I am often not at the computer that does the work.** It is connected to the hardware that I work on, and agents can be busy on it
  for a long time, so I can not take it with me. From my laptop I can look at the work now and then and answer what the agents ask.
  I often need VESC Tool or a terminal on the other computer to do that, so both can be used from the laptop too.
- **I often change screens and sitting positions** when I work like that. Therefore all text can be resized quickly while everything is
  open. It is the same with programs from the other computer, which can be started for another text size and screen resolution. There is
  less emphasis on getting the sizes perfect from the start, and more on being able to adapt them quickly.
- **I find things that bother me all the time**, and change them while I use VESC Desk. So it is central that it can save the state of
  the entire application and its tasks, be fixed, and be restarted to get back to where I was, with the new work in it. That includes not
  restarting the terminals. It is also why VESC Desk on the other computer can be updated with the latest AppImage from the
  connection itself, and goes on from there.
- **I want to get going quickly on a new computer**, with the way that I work. That is why the rules that I give to agents are here
  too, see [A new computer](#a-new-computer).
- **The agent is a part that can be replaced.** VESC Desk uses all that Claude Code can do, as that is what I work with, and holds nothing
  back to suit others. But what I have, what I know and how I work is in plain files that I own, and does not depend on what a company
  decides next. See [Another agent](#another-agent).

## Get it

Take the package for your system from the [release page](../../releases/latest). They are built from the latest `main`, and the
☰ menu shows from which commit and day yours is.

- **Linux:** make `vesc_desk-x86_64.AppImage` executable and start it. **Add to the Application Menu** in the ☰ menu makes it start
  like other programs.
- **Windows:** unpack `vesc_desk-win64.zip` and start `vesc_desk.exe`.
- **macOS:** open `vesc_desk-macos.dmg`. It is not signed, so macOS asks before it opens it the first time.

Or [build it](#build-it) yourself.

### Install and log in

Only git is always needed. **Install and Log In** on the Home tab and in the ☰ menu shows which of the others you have, with the command
for each one that is missing. **In a Terminal** writes it in a terminal, where it runs when you press Enter.

![Which programs are installed, and the commands for the others](doc/install.png)

| For | You need | On Linux |
|---|---|---|
| Everything | git 2.31 or later | `sudo apt install git` |
| Claude in a terminal | Claude Code | `curl -fsSL https://claude.ai/install.sh \| bash` |
| The chat with Claude | [claude-agent-acp](https://github.com/agentclientprotocol/claude-agent-acp/releases), which has a Claude Code with it | Unpack its archive to `~/.local/share/vesc_desk/agents/` |
| Codex in a terminal | [Codex](https://github.com/openai/codex) | `curl -fsSL https://chatgpt.com/codex/install.sh \| sh` |
| The chat with Codex | [codex-acp](https://github.com/agentclientprotocol/codex-acp), which needs Node.js | `npm install -g @agentclientprotocol/codex-acp` |
| Opening another computer | SSH, and its server on the work computer | `sudo apt install openssh-server` |
| [Windows of its programs](#programs-with-windows) | Xpra 6 or later on both | The command in the window |

**To log in to Claude**, click **Log In** where the chat or that window says that you are not logged in, or run `claude auth login` in a
terminal. It opens a page in the browser, or shows the address of it, which you can open on any computer. When the page gives you a code,
paste that in the terminal. The login is kept by Claude Code and is the same for the terminals and the chat. For Codex it is `codex login`.
VESC Desk does not see your login.

### A new computer

1. Get the package and start it, as above.
2. Open **Install and Log In**, which has a command for all that is missing.
3. Get this repository and run `agents/setup.sh` in it, with the name of the agent when it is not Claude Code. Then it follows the same
   rules as mine: `agents/AGENTS.md` is about code that I can follow, [state and data](#state-and-data), how I like the work done, git, and
   no advertisement for the agent in my repositories. Read it first, and change what you want to have in another way. For Claude Code,
   [agents/claude](agents/claude/README.md) has the settings that turn the advertisement off in the program itself, and tells which kind
   of rule belongs where, as one in the wrong place is easily ignored. The script never overwrites rules that you have already, it shows the
   differences, and other settings stay. It makes copies, so run it again after a change here.
4. Open your [repository sets](#repository-sets), which are the part of VESC Desk that is made to be shared between computers. For everything
   else see [To move, copy or remove it](#to-move-copy-or-remove-it).

### Updates

VESC Desk looks at the release page once a day for a newer one, and a button at the top right says when there is one. On Linux
**Update** downloads it, checks that it arrived whole and that it starts, and replaces the AppImage. You restart it when you want to. On
Windows and macOS, and when it is not an AppImage, the button opens the page. Nothing about you or your repositories is sent for that,
but GitHub sees the address of your network as for each download. **Check Every Day** in the ☰ menu turns it off.

**Check for Updates** in the ☰ menu asks right away. It is the same for a program that you built yourself. One is newer when its commit
is later, and **Update** then puts the one from GitHub in the place of yours.

## Start

Choose **Add Folder** on the Home tab, or drop a folder on the window. It can be one repository or a folder with several.
Click a file in the list to see its changes. Every control has a tooltip, and the ☰ menu has all shortcuts. There are only a few, for what
is used often, and most are as in other programs.

![Home](doc/start.png)

![The menu with all shortcuts](doc/menu.png)

## The parts of the window

### Tabs

Home is where you start, and **+** (Ctrl+T) opens another tab. Each set of repositories has its own tab, with its open files, the position
in them, its comments and its terminals. All of it is saved all the time, so the next start goes on where you were. Right-click a tab to
rename it, and drag it to another place. **Save a Copy** in the ☰ menu makes a file of it, which starts without agents and terminals when
it is opened again.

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

Files that you click share one tab. Double-click to keep it open. Alt+Left goes back to where you were, also in another repository. The
row above the text has the folder of the file: click it to open the folder, or right-click it to copy the path.

Files that another program is for, such as those of KiCad, have its icon in the lists. Click the icon to open the file with it.
**Open in** in the right-click menu does the same.

### Files

**Files** has everything in the repositories in its folders, also what did not change. It goes to the file that is open, so it shows what
is beside a change, and **Show in Files** in the right-click menu of the other lists does the same. Click a folder to open it, or a file
to read all of it, with marks at what changed. Folders and files with changes have the number of lines beside them.

What git ignores, such as what a build makes, is not there until you turn on **Also Those That Git Ignores** in the menu of the button with
the sliders. Those files are gray, and the search still leaves them out. VESC Desk does not notice when they are written, so close their
folder and open it again to see what is new. Submodules are repositories of their own, so add the folder of one to see what is in it.

**Open Terminal Here** in the right-click menu starts a shell in that folder, or in the folder of the file.

![All files of a repository](doc/files.png)

### Side by side

The button above the text, before **Ask**, shows the text as it was before at the left and as it is now at the right. It works for
the changes, for a whole file and for commits, and there are two styles:

- **Joined with Bands**: each side is as it is, and bands between them show what became what. More fits on the screen.
- **Lines Beside Each Other**: there are empty lines where only the other side has something.

A Markdown file can also be **Beside Its Page**: the text at the left, the page that it makes at the right, and bands from each
change to the paragraph, list item or table that it is in. Both scroll together.

![A Markdown file beside its page](doc/beside-page.png)

**Side by Side** in the ☰ menu switches between one text and the style that was used last. Markdown files have a choice of their own. A
file that is new, or that did not change, has only one side.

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

### PDF

A PDF is shown with all of its pages, and one that changed as it was beside how it is now. Both sides scroll and zoom together.
When it is written again, such as by LaTeX, it stays where you are.

- **Pan** lets you drag the pages with the mouse, and the middle button always does that. **Select** marks text, and a double click
  a word. Ctrl+C copies it.
- The slider zooms, and Ctrl+Scroll does it where the mouse is. **Fit Width** goes back.
- Write another page number at the right to go there.
- **Find** (Ctrl+F) also works here. The first time in a PDF with a thousand pages it can take a second or two.

What changed between the two is not marked, and links do nothing. PDFs are read by PDFium, which is also in Chrome.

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

**Review** lists the commits of a branch in place of the files, since it left the branch that it is compared with. Click a commit to see
its message and all that it changed, or open it in the list for its files. **All Changes** is everything together, also what is not
committed. The button on a commit shows its whole message, as in the [Log](#log).

**Description** at the top is a page for the text of the pull request. It is saved while you type, one for each branch, in the
config folder and not in the repository. **Copy** puts it in the clipboard for the website.

![The commits of a branch and the description of its pull request](doc/review.png)

### Log

**Log** lists all commits of a repository, with the names of branches and tags, and lines that show how branches split and merge. Click a
commit to see its message and all that it changed, or open it in the list for its files. Above the list you choose the repository and the
branch, which does not check it out, or all branches together. The filter finds words in the message, the author, the hash and the names
while you type.

**Log of This File** and **Log of This Folder** in the right-click menu of all lists show only the commits that changed it, for a
file also those from when it had another name.

The button on a commit shows its **whole message** in a dialog, with buttons to copy the message or the hash. The dialog can stay open,
and shows the message of each commit that you click then.

![The log of a repository](doc/log.png)

![The message of a commit](doc/message.png)

### Markdown

Markdown opens as a page in a tab of its own: from **Open File** on Home, by dropping it on the window, with `vesc_desk page.md`, or
with **Page** above a file in a repository. It looks as on GitHub, with tables, task lists, notes and the colors of code, also of
LispBM. Pictures are only shown when they are on this computer, so that nobody is told what you read.

**Both** and **Edit** show the text of the page. The spelling is checked in English a moment after you stop typing. Right-click a
word that is underlined to correct it or to add it to your dictionary. Nothing is written before **Save** (Ctrl+S), but what is not
saved is still there after a restart.

When another program changes the file it is loaded again, and you are asked first when you changed it too. What is new is marked, and
a line above the page says how many places were changed. **Next** goes from one to the next and says what was removed, and **Done**
takes the marks away.

To open Markdown from the file manager on Linux, choose **Add to the Application Menu** in the ☰ menu and answer yes to the question
about it. The same place takes it out again. On Windows choose VESC Desk with **Open with** for a `.md` file.

![A page and its text](doc/page.png)

### Comments and agents

Select lines, or drag over the line numbers, and press **Comment**. The comments are collected at the left, from as many files and
repositories as you want, and stay at their lines when the file changes. **Send** gives all of them to an agent, with the lines that they
are about.

![An agent shows two places, and a comment is written](doc/agents.png)

- **Agents** lets programs such as Claude Code and Codex see what is open in this tab, and show you places in it.
- **Ask** sends what you write to an agent, together with what you look at: the repository, the branch, what it is compared with, the
  file and the lines that you selected. **Copy for an Agent** puts the same in the clipboard, for one that is not connected.
  Above a page it sends what you want changed there. When the agent has written it, what is new or different is highlighted.
- **Pictures**, the camera, lets agents take pictures of this window too, so that you can say "this button looks wrong". A picture
  has everything in the window, also the terminals and comments that you did not send, so it is off until you turn it on. The line
  at the bottom left says when one was taken.

### Chat with an agent

**Chat** at the bottom right starts a chat with Claude in the repository that you look at. You choose whether it is at the right side or
below, beside the terminals. Another click hides the panel with the chats. You can also right-click a repository. What Claude writes,
each step that it takes and the changes that it makes come below each other while it works. The button in the corner of the panel puts it
at the other place. Drag the line beside it to divide the width. When it is dragged to the edge it is hidden.

![Claude asks before it changes a file](doc/chat.png)

- **Its questions** have buttons, with the change or the command that they are about. VESC Desk never answers for you. The button
  with the mode, such as **Manual**, has what it does without asking, and Claude Code starts with the mode in its settings.
- **Paste or drop** pictures and files to send them along. `/` lists the commands. Enter sends, and what you write while it works
  is read after the step that runs, so that you can correct it on the way. Commands with `/` wait until it is done. Esc stops it.
  While the panel is hidden the button **Chat** tells when it asks you something.
- **Usage** above the text that you write is how much of your plan is used. Click it for the limits of 5 hours and of a week.
  Each has a bar with what you used and a line at where the time is, and tells when it starts again. It comes from Claude Code.
  Below it says if extra usage is on, which goes on after a limit and is paid for apart from the plan. Then comes what the
  tokens of the last 24 hours and 30 days would cost without a plan. That is added up from the conversations that Claude Code
  saved on that computer, which it removes after 30 days, and only when you open it. The files are not documented, so it can
  stop working with a new version of Claude Code. The prices are in `res/prices.txt`.
- **It asks before it can cost more than your plan**, and sends nothing until you press **Use It Anyway**. That is when extra
  usage is on, or when Claude Code is not logged in with a plan, such as with an `ANTHROPIC_API_KEY` from your shell or the
  settings of a folder. What you answer is for all chats on that computer until VESC Desk is started again or this changes. What
  it already works on then is not stopped. It only knows what Claude Code tells, and is only for the chat and not for Claude in
  a terminal.
- **What you look at** is known to it when it needs that, so "why is this so slow?" works for the lines that you selected.
- **Earlier conversations** in the same folder are listed in a new chat, also those from the terminal. Do not go on with one that is
  still open somewhere else. The × and **Delete All** delete them for good, also for Claude in a terminal, but not those that are
  still open or from the desktop app of Claude, which has its own list. Claude Code deletes old ones by itself too, after 30 days when its settings do not say something else.
- **After a restart** the conversation is there again. What it was doing is stopped, so VESC Desk asks before that.

![How much of the plan is used, and how far the time is](doc/chat-usage.png)

The chat uses the Claude Code that you have, with its login and settings, through the
[Agent Client Protocol](https://agentclientprotocol.com). When something is missing for that it says so, with a button that
[installs it or logs in](#install-and-log-in), also when the chat runs on another computer.

**Chat with Codex** works the same way, but nobody has tried it yet.

### Terminals

The button at the bottom, or F12, slides them up on Linux and macOS, and hides them again. What runs in them goes on while they are
hidden. Each repository has one, **+** or Ctrl+Shift+T adds more, and **One per Repository** closes them again. Chats stay. The name
of a tab is the repository or folder where its shell is now.

![A terminal below the changes](doc/terminal.png)

- **To start Claude Code or Codex** in one, click the star beside **+**, or right-click a repository. It is told how to show you
  things in this window, and **Agents** is turned on for it. When it is not installed, you get the command that does that.
- **After a restart** of VESC Desk everything in the terminals goes on. When you close the tab or VESC Desk the programs end, after a
  question. As in other terminals, those that were started with `nohup` do not.
- **Claude Code and Codex** that ran when VESC Desk was closed, or when the computer was turned off, go on with their session when
  you see their terminal again. When it is not known which session it was, the latest one of the folder is used. This only works
  on Linux.
- **A conversation that Claude Code moved to the background** goes on too. It does not end with the terminal or with VESC Desk, which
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

All other keys go to the program, so shortcuts such as Ctrl+P only work outside of the terminal. The **?** beside the terminals has the
keys, what goes on after a restart, and how terminals and programs with windows work from another computer.

### Another computer

Go on with what is open on your work computer from another one, such as a laptop on the sofa. VESC Desk has to be open on both, and
the work computer needs Linux and an SSH server that you can log in to (`sudo apt install openssh-server`).

1. On the work computer, turn on **Other computers** at the bottom of its Home tab. It is off until you do that.
2. On the other one, click **Another Computer** on the Home tab or in the **+** menu, and write its address for SSH, such as
   `name@192.168.1.20` or a name from `~/.ssh/config`.

With **Show in Network** on the work computer the other one lists it on its Home tab after a few seconds, and a click opens it. For that
the names of the computer and of your user are sent to all computers in the network, but no names of repositories. It is off each time
that VESC Desk starts. Anybody in the network can send such a name, so look at the question of SSH the first time that you open one.

The computers that you used before are on the Home tab too, also when they do not show themselves. A green dot means that VESC Desk is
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
  message, and are removed there when VESC Desk is closed or restarted.
- **The two bars on its tab** are the processor and the memory of the work computer, and a bar is yellow from 90 %. Click
  them for the last minutes, each core, the free space on its disks and the programs that take the most, which is updated while it is
  open. Disks in the network are not there.
- **With a key it just connects.** Otherwise SSH asks for your password in the tab. VESC Desk does not keep it.
- **It is the same terminal in both windows**, and everything runs on the work computer. A terminal can only have one size, which is
  that of the window you typed in last. In the other one there is empty space beside it, or a part of it can not be seen.
- **Updating one is enough.** When one of the two is newer, the tab has the button **Update Here** or **Update There**. After a question
  the newer AppImage is copied over SSH and replaces the other one when it starts. VESC Desk on the work computer then starts again as soon
  as no chat is working, and what runs in its terminals goes on. Here you restart it yourself. This is only for AppImages on Linux.
- **When the connection is lost** the programs go on. All of it is gray until it is back, and then shows what is open on the work
  computer and what was written meanwhile. What you sent to an agent just before arrives then, and only once.
- **Agents are kept out.** Only a VESC Desk that the SSH server of the computer started is let in, so that nothing but you presses
  Enter. That is for agents that use the commands of VESC Desk. It does not stop a program that runs as you and wants to get around
  it, for example one that can log in with SSH itself, as that one can change your files and run what it wants anyway.
- **The description of a pull request** is a tab of its own when you open it from the other computer, in both windows. It is saved by
  itself there too, and **Copy** puts it in the clipboard of the computer where you click it.

#### Who can get in

**Read this before you turn on Other computers.** Who gets in can type in your terminals. That is the same as sitting at the computer as
your user, with all your files, keys and what is connected to it. And this is a program [that I have not reviewed much](#how-it-was-made).
I know SSH, networks and Linux well enough to find that acceptable for my own use, in my own network. Decide for yourself, and leave it
off if you are not sure. All else in VESC Desk works without it.

- **SSH is the lock.** VESC Desk has no password and no encryption of its own, and opens no port that one can connect to. It lets in who
  can log in as your user with SSH. So your SSH server has to be set up well: log in with keys, turn off passwords, and keep it updated.
  Who has the other computer gets in too, so give the key a password.
- **The SSH server is there in every network.** It normally answers in all networks that the computer is in, also when VESC Desk is closed
  and also on the Wi-Fi of a café. On a laptop that you take with you, stop it or block it with a firewall there.
- **Do not open a port to the internet for this**, in the router or in a firewall. VESC Desk is made for a network at home that you trust
  more than the rest. To reach it from somewhere else, use a VPN to your home, or an SSH tunnel through a computer that is set up for
  that. Then only that has to stand against the internet.
- **Show in Network only sends names**, and only in local networks. But a public Wi-Fi is a local network too, so leave it off there.
  VESC Desk listens for such names while Home is in front, on UDP port 47653. It ignores what comes from the internet, and what it hears
  is only shown as an address to try.

#### Programs with windows

Start a program in a terminal on the other computer, such as `vesc_tool`, and its window opens there. The program runs on the work
computer, with the files and the USB devices of that one, and only its windows are on the other one. You can move them between
your screens and copy and paste as with all others, and the name of the computer is in the title.

A click on the icon of a file, such as that of a KiCad project, does the same with the program that the work computer has for it. Each
of its windows, such as the board and the 3D viewer, is one of its own that you can place where you want.

This is done with [Xpra](https://xpra.org), which has to be installed on both computers. When it is missing on one of them, there is a
button with a window beside the terminals that says where, and has the command that installs it. The package also turns on a service
that can be reached from the network. VESC Desk does not need it, so the command turns that off first.

- **The terminals open programs where you are.** A small window in the tab of a terminal, in the color of its repository, says that it
  does. When you open the terminals
  on the other computer, those that were opened on the work computer are cleared and get a new shell in the same folder for that.
  One where something runs, or where a command is half written, stays as it is until that is done. **One per Repository** does it at
  once, and asks before it ends a program.
- **The windows follow you.** They are on the computer where you typed in such a terminal last, also when you come back to the work
  computer. They all move together.
- **Their text is as large as on this computer.** The menu in the upper left corner has other sizes, in **Text Size in Programs**.
  Many programs only look at that when they start, so start them again after a change.
- **The programs go on** when the connection is lost and when VESC Desk is restarted, and their windows come back after that. When
  VESC Desk is closed on the work computer they are closed with it, after a question with the titles of the windows.
- **Some programs only run once**, such as Nautilus and most browsers. When one is open on the work computer already, the new window
  opens there. `nautilus -q; nautilus` ends that one first, with its windows. To look at files, the Nautilus on the computer where
  you sit is simpler: press Ctrl+L there and write `sftp://name@computer/`, as for SSH.
- **Graphics are drawn by the processor** of the work computer. That is fine for VESC Tool and for a small board in KiCad,
  where the 3D viewer is slower, but not for games or large 3D models. For those you can install [VirtualGL](https://virtualgl.org) on
  the work computer and start the program with `vglrun -d egl0 <program>`, which uses its graphics card. VESC Desk has nothing to do
  with that. VESC Tool was slower with it in a large window, large models were not measured, and a Flatpak or a Snap may not work with it.
- **Memory:** about 350 MB on the work computer and 250 MB on the other one while it is used. Within a minute after the last
  program and terminal that use it are closed, that is given back.

### The log

VESC Desk writes down what you search for, open and use, so that an agent can find out what to improve, such as a search that had
the wrong things first. **Nothing is sent anywhere.** It has the names of files and what you searched for, but not what you write to
agents. Home shows how large it is, with a button to clear it and a switch to turn it off.

There is one file for each time that it runs, at most 100 files and about 20 MB, in `~/.config/vesc_desk/logs/` on Linux,
`~/Library/Preferences/vesc_desk/logs/` on macOS and `%LOCALAPPDATA%\vesc_desk\logs\` on Windows. `vesc_desk log` tells which
searches did not have the right thing first.

## Repository sets

A Markdown file can describe repositories that belong together. VESC Desk opens all of them in one tab, and the same file tells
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

Open the set with `vesc_desk kettle.md`, from Home or by dropping it on the window. Home lists the sets that you opened before and
those around the working folder. **Save as Repository Set** in the menu makes one of the repositories in a tab, and
**Edit** opens it as a page.

## Another agent

Which agent is the best, what it costs and who may use it changes all the time. So it should take an hour to move to another one, and not
weeks. All that matters is in files that are yours: the code in git, the rules in `agents/AGENTS.md`, and [the state](#state-and-data) of
VESC Desk in one folder.

VESC Desk is made for Claude Code first and there is no common layer that all agents have to fit in, as that would make it worse with each
of them. This is what works with which one today:

| In VESC Desk | Claude Code | Codex | Others, such as Antigravity |
|---|---|---|---|
| Changes, files, search, review, pages, terminals, another computer | Yes | Yes | Yes, also with none at all |
| The commands [for agents](#for-agents), such as `vesc_desk show` | Yes | Yes | Yes, for all that can run a command |
| Comments and **Ask** | Yes | Yes | Yes, written in its terminal, or with **Copy for an Agent** |
| The star that starts it in a terminal | Yes | Yes | No. Start it yourself, and give it what `vesc_desk guide` prints |
| Goes on with its session after VESC Desk was closed | Yes | Yes | No. A **Restart** keeps it running, as all in the terminals |
| The chat | Yes | Built, but not tried | No |

The chat uses an open protocol, the [Agent Client Protocol](https://agentclientprotocol.com), and Antigravity has it too (`agy acp`). So
another agent there is a small change and not a new chat: the list of agents is `agents()` in `src/tools.cpp`, and how one is started and
goes on with a session is in `src/codingagents.cpp`.

### To move to Google

For personal accounts, Google replaced Gemini CLI with [Antigravity CLI](https://antigravity.google/docs/cli) in June 2026. This is from its
documentation in December 2026. I have not moved, so it is not tried:

1. Install it with `curl -fsSL https://antigravity.google/cli/install.sh | bash` and log in with `agy login`.
2. Run `agents/setup.sh antigravity`. It puts the rules in `~/.gemini/GEMINI.md`, which Gemini CLI reads as well. In a repository both read
   `GEMINI.md`, and Antigravity also `AGENTS.md`, but not `CLAUDE.md`.
3. In `agy`, `/migrate-agent-settings` takes over skills, commands and MCP servers from Claude Code. It takes a copy of the rules too, so
   remove one of the two. Rules of a single project, hooks, permissions and what Claude Code remembered do not come along.
4. What it remembered is in Markdown files in `~/.claude/projects/<folder>/memory/`. Tell the new agent to read `MEMORY.md` there, and to keep
   what still counts.
5. Start it in a terminal in VESC Desk with `agy -i "$(vesc_desk guide)"` and turn on **Agents**. `agy -c` goes on with the latest
   conversation in the folder.
6. There is no setting for advertisement in commits in its documentation. The rule in `GEMINI.md` asks for it, so look at the first commits.

For Codex it is `agents/setup.sh codex`, which makes `~/.codex/AGENTS.md`.

**A conversation does not move.** Each agent has its own format for them. For long tasks let the agent write down what is decided, done and
left in a file as it goes, and not first when you want to leave, as you may not be able to ask it then.

## State and data

Over many years of development I have realized that clever, clean code often is much less important than the decisions about where state
and data is and how it moves, both between places and over time, as a project is developed and maintained for long. So this is all of it.

In short: **everything that VESC Desk remembers is in one folder, in text files that you can read.** Your repositories, git, the
conversations with agents and logins are not in it, only the names of where they are.

### Where it is

The folder is `~/.config/vesc_desk/` on Linux, `~/Library/Preferences/vesc_desk/` on macOS and `%LOCALAPPDATA%\vesc_desk\` on
Windows. When `XDG_CONFIG_HOME` is set, it is `$XDG_CONFIG_HOME/vesc_desk/` on all of them.

| In that folder | What it has |
|---|---|
| `vesc_desk.ini` | What is for the whole window: which tabs are open and in which order, its size and place, text size, colors, the choices that new tabs start with, the addresses of other computers, and whether they are let in |
| `tabs/<name>-<id>.vesc_desk` | A tab with repositories. The id is made from the path of the folder or set that was opened |
| `tabs/page-<id>.vesc_desk` | A tab with a Markdown page |
| `tabs/computer-<id>.vesc_desk` | A tab with another computer |
| `descriptions/<repository>-<branch>-<id>.md` | The description of a pull request. The id is made from the path of the repository and the branch. The `.vesc_desk` beside it is how the page was shown |
| `words.txt` | The words that you added to the spelling check, one in each line |
| `logs/*.jsonl` | [The log](#the-log), one file for each time that VESC Desk ran |

The `.ini` and `.vesc_desk` files are the INI format of Qt, with names and values in text. What is in those of the tabs:

- **Repositories:** the paths, what each is compared with, the folder that it is limited to, its color, and whether it and its older
  files are open in the list. Also the order of the files, what counts as older, and whether files that git does not track or ignores are shown.
- **Where you are:** the open files and where they are scrolled to, the last places that Alt+Left goes back to, the open folders, the
  list that is in front, the search, the filter of the log, and how large the parts of the window are.
- **What you wrote:** comments with the lines that they are about, and the text for an agent that is not sent yet.
- **Terminals:** the folder of each one, and which session of Claude Code or Codex ran in it. Not what is on the screen.
- **Chats:** the agent, the folder, the id of the conversation, and what you began to write. Not the conversation.
- **Whether agents are allowed** in the tab, and to take pictures.
- **A page:** where you were in it, the pages before it, the repository and the branch when it is the description of a pull request, and
  when it is not saved all of its text, with how the file was before that.
- **Another computer:** its address, which of its tabs was in front, sizes, and the text size for its programs. Nothing of what is
  shown there.

A few things are in other places, on Linux:

| Where | What | When it goes |
|---|---|---|
| Markdown files and repository sets | What you write in them, where you saved them | They are yours |
| `<anything>.vesc_desk` | A tab that you saved with **Save a Copy**. When you open it, it is itself the state of that tab, and goes on being saved there | They are yours |
| `~/.local/share/vesc_desk/agents/` | The program for chats with Claude, when you installed it from VESC Desk. Each version has its own folder, and the newest is used | Remove old ones yourself |
| `~/.local/share/vesc_desk/vesc_desk` | A link to the program, so that SSH finds it | When you turn off **Other computers** |
| `~/.local/share/applications/` and `icons/`, `~/.config/mimeapps.list` | The entry in the application menu, and that Markdown opens with it | **Remove from the Application Menu** |
| `/run/user/<id>/vesc_desk.socket` | The socket for `vesc_desk` commands and for SSH, and a lock so that it only runs once | When it ends |
| `/run/user/<id>/vesc_desk-windows-*/` | For the screen that programs with windows are on | With the last of those programs. After a crash when you log out |
| `/tmp/vesc_desk-*/` | Files that you add to a chat from another computer, and the copy of the tabs that such a window shows | When VESC Desk ends or restarts. After a crash they stay until `/tmp` is emptied, which most systems do when they start |
| `/tmp/vesc_desk-*.png` | Pictures of the window that an agent took | When the agent removes them, or with `/tmp` |
| `<the AppImage>.new` | A newer version while it is copied. It replaces the old one, which is not kept | At the end. If that was interrupted, at the next update |

And some of what you see belongs to other programs. VESC Desk asks them for it, and does not save it:

- **Changes, files, commits and branches** are read from the repositories each time. Diffs and search results are only in memory.
- **Conversations** are kept by Claude Code (in `~/.claude/`) and Codex. VESC Desk has the id, and lets them load it.
- **Logins** are kept by Claude Code, Codex and SSH.

### When it is saved

There is no button for it. A tab is written a second after something changed, and at least every ten seconds or so while things change all
the time, such as when you scroll. A page and a description are written a second after you stop typing. For a page that is only its
`.vesc_desk` file. The Markdown file itself is only written when you save it, while a description is saved to its `.md` by itself.

The `.ini` and `.vesc_desk` files, pages and sets are written to a new file first, which then replaces the old one. So a crash or a power
cut leaves the one from before, and you lose the last seconds. When a file can not be written, such as with a full disk, only pages with text that is not saved tell you when you close
them. The rest says nothing.

### A restart, and what is lost otherwise

| | **Restart** in VESC Desk, also to a newer one | Close and start it again | A crash or a power cut |
|---|---|---|---|
| Tabs, places, comments, text that is not saved | Stay | Stay | Stay, up to the last seconds |
| Programs in terminals, and what is on the screen | Go on | End, after a question | End |
| The terminals themselves | Stay | A new shell in the same folder | A new shell in the same folder |
| Claude Code and Codex in a terminal | Go on | Go on with their session | Go on with their session |
| Chats | What they do now is stopped, after a question. The conversation stays | The same | The same, without a question |
| Programs with windows, from another computer | Go on | End, after a question | End |

For a restart, VESC Desk first starts the new program with `--version`, and stays as it is when that fails. Then it saves everything and
is replaced by the new program *in the same process*, so the shells still belong to it. The open terminals and what is on their screens
are handed over in memory, and on Linux never get to the disk. When the new program does not take them, the system closes them and what runs in
them ends.

### Between versions

**The files have no version number.** Each value has a name. A version that does not know a name leaves it alone, and one that misses a
value uses what is normal for it. A number that is out of range is changed to the nearest one that makes sense. That gives this:

| | What happens |
|---|---|
| A newer VESC Desk with older files | They open. What is new starts with its normal value |
| An older VESC Desk with newer files | They open, without what it does not know. When it saves, single values that it does not know stay, but those *inside a list*, such as something new about each repository or comment, are gone |
| A value that got another name or meaning | The old one is not used any more, unless there is code to convert it. So far there is one such case: chats that were among the terminals before they had their own panel. When **Side by Side** got more styles, the old choice was just forgotten |
| Restart to a version with another format for terminals | That format has a number. When only the one for the screens differs, the programs go on and the screen starts empty. When the one for the whole list does, they end |
| Two computers with different versions | The connection has a number too, and it has to be the same. If not, you are told so. What they say to each other first never changes, so the older one can still be updated from there |
| Markdown, descriptions, `words.txt` | Plain text, which works with everything |

This is what the code does, and a test opens a file with values that are missing, unknown and out of range. But VESC Desk is new, so there
is no experience yet with files that are years old. When you change the code: give a value with another meaning a new name, keep the
meaning of the old one, and only add to the end of what is saved as a number.

### How it moves

- **To an agent in a terminal, or one that uses the commands:** over the local socket, only when **Agents** is on, and only what it asks
  for or you send. What you send is also what it sees.
- **To a chat:** what you write, with its files and pictures, goes to the program for it on this computer, which sends it to Anthropic
  or OpenAI as in a terminal.
- **To your other computer:** all of it goes through SSH. The work computer has the state. The other one gets a copy of what is open in a
  tab, sends back what you do, and keeps the copy in a temporary folder. How large the parts are, the zoom and the tab in front are not
  sent, as each window has its own. When both changed something while the connection was lost, what the work computer has counts, and
  comments, repositories, chats and text that you wrote are added to it instead of being lost. Files that you add to a chat are copied
  there, and a newer AppImage in the direction that you choose.
- **To all in the network:** the name of the computer and of your user, only while **Show in Network** is on, and never to the internet.
- **From GitHub:** once a day whether there is a newer version, see [Updates](#updates). Nothing is sent but the request.
- **To nobody else.** There are no statistics and no reports of crashes. The log stays in its folder.

### To move, copy or remove it

- **Start from the beginning:** close VESC Desk and remove or rename the folder. One tab: remove its file in `tabs/`.
- **Backup, or another computer:** close VESC Desk and copy the folder. All paths in it are absolute, so your repositories and your home
  folder have to be at the same places there. For the repositories alone a [repository set](#repository-sets) is better, as its paths
  can be relative.
- **A folder that was moved or renamed** is another one for VESC Desk. Its tab opens with an error at the repository, and when you add
  it at its new place it starts without what was remembered. The same goes for a description when the branch gets another name. The old
  file is still there, and can be renamed or copied from.
- **What is never removed by itself:** the files of tabs with repositories that you closed, so that Home can open them as they were, also
  when the repository is not there any more, and the descriptions, also when the branch is gone. They are small, but they get more over the
  years. Look in `tabs/` and `descriptions/` now and then, and remove what is old while VESC Desk is closed. The files of pages and other
  computers are removed when you close their tab, and old logs by themselves.
- **Who can read it:** the files have the normal rights of your system, which often lets other users of the same computer read them.
  Comments with lines of code and text that is not saved are in them. Only the log, the socket and the pictures are just for you.
- **A `.vesc_desk` file from somebody else** opens without its agents, chats and terminals, so that it can not start anything.

## For agents

This is what you need to set up VESC Desk for a user and to use it. `vesc_desk --help` has the same. When `vesc_desk` is not in
the path use the whole path of the program, such as `build/vesc_desk` here.

To make a repository set:

1. Find the repositories that belong together. `git -C <folder> worktree list` shows the worktrees of one.
2. Write a `.md` file as above, one list item for each, beside the repositories or in the one that the others belong to. Say in
   the text after each link what it is and how it depends on the others. Do not guess that, read their README files.
3. Run `vesc_desk check <file>.md`. It says for each one whether it was found, and ends with an error when something is wrong.
4. Run `vesc_desk <file>.md` in the background, or tell the user to. It opens the window, or a new tab when it is open.

To work with the user, who has to turn on **Agents** in the tab first:

```
vesc_desk status                 What the user sees: file, lines, selection and repositories
vesc_desk show src/net.cpp:120-134 --note "The retry is here" src/net.h:20 --note "The limit"
vesc_desk show src               The changes in this folder, and only those. With . all of the repository again
vesc_desk screenshot             A picture of the window, when the user means something that they see
vesc_desk type "make test"       Writes a command in a terminal, in the folder that you are in. The user reads it and presses Enter
vesc_desk wait                   Ends when the user sends something, and prints it
```

- Run them in the repository that you work in. They go to the tab that has it.
- Use `show` when the user asks where something is. Name several places in the order in which they are best read.
- Run `wait` in the background, do what it prints, and run it again.
- `screenshot` prints the name of a file, which you can remove when you have seen it. The user has to turn on **Pictures** for it.
- When a command says that agents are not allowed or that it can not be reached, go on without the window.

To improve the search of VESC Desk itself, start with `vesc_desk log`.

The commands talk to the window over a local socket that only the same user can open. They can change what the window shows, but
not files or repositories, and they can not run anything. A command from `type` is only written at the prompt of a terminal that
nobody used yet, and VESC Desk refuses one with more than a line or with characters that can not be seen. `vesc_desk page.md`
opens a page for the user to read.

## Build it

It needs Qt 6.8 or later, CMake 3.21 or later (3.25 for Qt 6.12), a compiler for C++20 and git. Qt PDF has to be chosen in the
installer of Qt, where it is under Extensions.

```
QT_DIR=/opt/Qt/6.12.0/gcc_64 scripts/build.sh --test
build/vesc_desk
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

The terminal is drawn by VESC Desk from what [libvterm](https://www.leonerd.org.uk/code/libvterm/) 0.3.3 makes of the control
sequences. It is in `terminal/libvterm`, with some additions that are marked with VESC Desk there.

For another computer, SSH runs `vesc_desk link` there, which only connects its input and output to the local socket that also the commands
of agents use. VESC Desk opens no port for that, and should not get one: a way in from the internet goes through a VPN or an SSH tunnel,
see [Who can get in](#who-can-get-in). Its only port is the one for UDP that hears the names in the network. The bytes that a program
writes go to both windows. One that can not follow gets how the terminal looks instead, so the program never waits for it. Repositories
are only read on the computer where they are: the other window asks for each diff, list, folder and search. Large answers are sent in
small parts, so that keys do not wait for them.

Very long diffs are cut: 50 000 lines for one file, 2000 for each file when all are shown, and the 2000 files that changed last.

## License

GPL version 3 or later, see [LICENSE](LICENSE). The fonts Roboto and Roboto Mono are under the Apache License 2.0, md4c and
libvterm are under the MIT license, and Qt under the LGPL version 3. PDFium, which is in Qt PDF, is under the Apache License 2.0
and the BSD license. The words for the spelling check are from SCOWL, see
[COPYRIGHT](spelling/COPYRIGHT).
