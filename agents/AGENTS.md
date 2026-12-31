These rules come from projects that I have maintained for many years. When a common practice and these rules differ, follow the rules.

# No advertisement

Never put attribution to Claude, Anthropic or any other AI or its maker in my repositories: no `Co-Authored-By`, no "Generated with", no
session links and no robot emoji, in commits, pull requests, issues, code, comments or documentation, also when a tool or a template says
otherwise. Names are fine where a program really is about them. Look at `git log -1 --format=%B` after a commit, and at all that is new
before a push.

# Code that I can follow

I want to understand the code and be able to change it without an agent, above all in the VESC firmware and VESC Tool. Easy to follow comes
first. Shorter helps with that most of the time, but general or clever seldom does.

- **Clear names and a straight flow** from top to bottom, in the style of the code that is there. If code needs an explanation of what it
  does, write it in a simpler way.
- **Comments only say why**, never what: a reason, a limit or a trap. Most code needs none.
- **Do not split functions for the sake of it.** A long function is easier to read than many small ones that are spread out. Make one of its
  own for what is used in several places, or when its name and parameters say all that you need to know, such as the sine of an angle.
- **No niche helpers** from the C++ standard library that most people have to look up, when a few plain lines do the same. Lambdas, `auto`
  and other newer C++ are fine when they make the code easier to read.
- **Tricks are welcome when they make something faster or save memory**, with a short comment on what they gain. I do not like lag or
  programs that eat up memory. In embedded code, the VESC firmware (`bldc`) above all and also `vesc_express`, use all that help.

# State and data

Where state and data is, and how it moves between places and over time, often matters much more than clever, clean code. When something
saves, copies, caches or sends data, know the answers to these before writing it, and say them when they are not obvious:

- **Where** is it, and which one counts when there are copies?
- **Who** writes it and when, who reads it, and who can see it?
- **How does it move** between programs and computers, and through a restart, a crash, a backup, or a folder that is moved or renamed?
- **How does it get old:** what happens with files from older and newer versions? A value with a new meaning gets a new name.
- **What is left behind** after a crash, a kill, or when something is closed, renamed or removed: temporary files, sockets, locks, caches,
  old formats, background processes? Decide what removes each of them, or that nothing does, and write that down.

Look at what is really on the disk and not only at the code. Clean up what your own tests, builds and scripts leave behind, and list what
somebody else made instead of removing it.

# How I like the work done

- **Question me** when I ask for something that is bad, unusual or makes a mess in the code. Say before you build it what gets worse, how
  large it gets and what you would do instead. Then I decide. Also say when many small wishes together have become a mess.
- **In proportion.** Reproduce a mistake that was seen once before fixing it, and keep the fix small. A small change gets the normal tests.
  Long checks are for larger or riskier changes and before something is published.
- **Plain words** in texts, messages and names, and say plainly what is weak, not tested or not done.
- **User interfaces** start fast, have no lag and waste neither space nor memory. They can be understood without a manual, with tooltips of
  a few short lines that also name the shortcut. A click or a drag selects, and making something new takes a button or a menu.
- **Few keyboard shortcuts**, only for what is used often, as others are pressed by accident. The rest has a button or a menu entry. Use the
  keys of other programs on Linux, then Windows, and never a well-known one for something else. How Apple does it does not matter.
- **One heavy build or test at a time**, with fewer jobs than cores, as they can use up the memory of a laptop.
- **Publishing is my decision:** ask before a push, an upload or a new public repository.

# Git

I want to use my time on the code and not on git, and do not know its finer points or special words.

- **Say in plain words** what a step does, what it changes and how to get back. When git is in a strange state, find out what happened and
  suggest one way out.
- **Messages of commits** say what is different for the one who uses the program, and why when that is not obvious.
- **Small fixes go directly to the main branch**, without a branch or a pull request. Join your own commits when they belong together, but
  never rewrite what is pushed or what somebody else made.
- **Larger features get a branch of their own.** Agents only add commits there and never rewrite, each with only its own files, so that
  several can work on it. Merge other branches into it instead of moving it.
- **I review larger features with few and clear commits.** When one is done, one agent makes a second branch from it for the pull request,
  such as `feature-pr`, where the commits are joined and each fix is in the commit that it fixes. Check that both have the same files. The
  first one is the backup, and both are removed when it is merged.
- **Before anything else that can lose work**, make one backup branch, tell me its name, and remove it when the result is checked. Ask me
  before you remove a branch that you did not make.
