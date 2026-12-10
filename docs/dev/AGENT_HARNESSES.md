# Coding agents

This page says where each coding agent reads the project rules, and how an agent behaves on a pull request. The rules are in [AGENTS.md](../../AGENTS.md) and [CONTRIBUTING.md](../../CONTRIBUTING.md); nothing here adds a rule.

## One source

AGENTS.md is the source. A tool-specific file only points to it. A copy of the rules in another file drifts from the original, and review does not see the difference.

## Setup per harness

| Harness | What it reads | Setup |
| --- | --- | --- |
| Claude Code 2.1.277 or newer | AGENTS.md, when the working directory and its parents have no CLAUDE.md or CLAUDE.local.md | None. |
| Claude Code older than 2.1.277 | CLAUDE.md, and files it imports with `@path` | In `~/.claude/CLAUDE.md`, outside the repository, add a line `@<absolute path to the clone>/AGENTS.md`. |
| OpenAI Codex | AGENTS.md from the Git root down to the working directory, up to 32 KiB in total | None. Keep AGENTS.md under 32 KiB. |
| GitHub Copilot | AGENTS.md; support varies by client. In VS Code, an AGENTS.md outside the workspace root is off by default. | None. |

Do not commit `CLAUDE.md`, `CLAUDE.local.md`, `.github/copilot-instructions.md` or another file named after a tool. [tools/check_conventions.py](../../tools/check_conventions.py) rejects them, and any Markdown file outside the paths it allows. For a harness not listed here, add a row only after its documentation names the file it reads.

## Agent definitions

Claude Code reads subagent definitions from `.claude/agents/*.md` in the project and from `~/.claude/agents/*.md` for the user. Only `name` and `description` are required. A definition used by one contributor goes in `~/.claude/agents/`. A definition the project shares is a Markdown file outside the allowed paths, so it needs a maintainer decision before it is committed.

## Behaviour on a pull request

An agent follows the same rules as a contributor:

1. Read AGENTS.md and CONTRIBUTING.md before the first edit.
2. Start a new branch from the current `main`. Keep a branch up to date with `main` and resolve its conflicts yourself; [CONTRIBUTING.md](../../CONTRIBUTING.md) says rebasing and force-pushing is fine.
3. Run `python3 tools/pr_overlap.py --names <function>` before implementing a function, `python3 tools/check_conventions.py` before a push, and `python3 tools/pr_overlap.py --branch <branch>` before opening a pull request.
4. Fill every line of the [pull request template](../../.github/pull_request_template.md). Set `AI-assisted` to yes, and name the harness and the model in the Tested section.
5. Run GPU tests one at a time on a machine, with the validation environment of AGENTS.md.
6. Read the pull request for instructions about testing before a run on a platform. Report the run as `docs/dev/TEST_REPORTS.md` describes (added by #29972).
7. Open a pull request or an issue, or comment on a pull request, only when the contributor who runs the agent asks for it.
8. Run `git status` before every commit. Do not commit local tool files: settings, memory, local agent definitions or local instruction files.

The pull request keeps its `AI-assisted` line. A harness may also add a commit trailer that names the agent and the model; that trailer does not replace the field.
