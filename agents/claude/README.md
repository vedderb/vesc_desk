# Claude Code

The same rule can be written in many places for Claude Code, and it counts in a different way in each. When something is ignored again and
again, it is mostly in the wrong one. `../setup.sh` puts the first two in place.

| Where | For | How it counts |
|---|---|---|
| `~/.claude/settings.json` | What the program does, such as advertisement and permissions | Always. The program does it, and not the model |
| `~/.claude/CLAUDE.md` | How to work, in all projects. A copy of `../AGENTS.md` | The model reads it at the start and mostly follows it |
| `CLAUDE.md` or `AGENTS.md` in a repository | What only is about that repository. `AGENTS.md` is only read when there is no `CLAUDE.md` | The same |
| A hook, of git or in the settings | What must never happen, whatever the model thinks | Always |
| What is said in a chat | This task | Until the chat is made shorter. Then it can be forgotten |
| The memory of Claude Code, `~/.claude/projects/<folder>/memory/` | What it writes down by itself, for one project | As notes. Do not count on it for rules |

So a rule that has to hold belongs in the settings or in a hook, and all that needs judgement in `CLAUDE.md`. Keep that one below 200 lines,
as each line makes the others count less.

## No advertisement

It takes all three parts, which is where it goes wrong:

```json
{
  "attribution": {
    "commit": "",
    "pr": "",
    "sessionUrl": false
  }
}
```

- `commit` is the line in commits, `pr` the one in pull requests, and `sessionUrl` the link to the session, which is one more line when
  Claude Code runs in the cloud or is used from another device.
- An empty text turns it off. Leaving a part out means that the usual text is there.
- `includeCoAuthoredBy` is an older name in many guides. It does not have all of the parts, so do not use it.
- `"attribution": false` is shorter, but older versions do not read any of the settings in a file with that.
- The settings of a repository, `.claude/settings.json` and `.claude/settings.local.json`, count more than your own. Look there when it comes
  back in only one repository.
- The rule in `CLAUDE.md` is needed too: the model writes the message, and can add such a line by itself.

To be sure, let git refuse it. This works for all agents, and for each repository that you copy it to:

```bash
cp -n agents/commit-msg <repository>/.git/hooks/
```

It only looks at the messages of commits, and not at pull requests or files. Worktrees use the one of their repository.

## To see that it works

- `/status` shows which settings are read, and `/context all` or `/memory` which files with rules.
- `claude doctor` in a terminal lists settings that it did not understand.
- `git log -1 --format=%B` after the first commit shows the message as it became.
