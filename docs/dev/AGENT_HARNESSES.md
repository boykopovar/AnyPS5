# Coding agents

This page says where each coding agent reads the project rules, and how an agent should work on a pull request. The rules are in [AGENTS.md](../../AGENTS.md) and [CONTRIBUTING.md](../../CONTRIBUTING.md). Where this page only recommends a practice, it says so.

## One source

AGENTS.md is the source. A tool-specific file only points to it. A copy of the rules in another file drifts from the original, and review does not see the difference.

## Setup per harness

| Harness | What it reads | Setup |
| --- | --- | --- |
| Claude Code 2.1.281 or newer | AGENTS.md by default, when no `CLAUDE.md`, `.claude/CLAUDE.md` or `CLAUDE.local.md` is in the working directory or above | None. |
| Claude Code 2.1.277 to 2.1.280 | The same, except in sessions on Amazon Bedrock or with telemetry disabled, which read CLAUDE.md files only | If those sessions need the rules, add an uncommitted `CLAUDE.local.md` with the line `@AGENTS.md` (see below). |
| Claude Code older than 2.1.277 | CLAUDE.md files only | The same `CLAUDE.local.md`. |
| OpenAI Codex | AGENTS.md from the Git root down to the working directory. The total is capped at 32 KiB by default (`project_doc_max_bytes`), and a directory's `AGENTS.override.md` takes priority over its `AGENTS.md`. | None. Keep AGENTS.md well under the cap. |
| GitHub Copilot | AGENTS.md; support varies by client. In VS Code, an AGENTS.md outside the workspace root is off by default. | None. |
| Gemini CLI | `GEMINI.md` by default; the file names are set by `context.fileName` in `settings.json` | In `~/.gemini/settings.json`, or in an uncommitted `.gemini/settings.json` in the clone, set `"context": {"fileName": ["AGENTS.md", "GEMINI.md"]}`. |
| Aider | Only the files it is told to read | In an uncommitted `.aider.conf.yml` at the root of the clone, set `read: AGENTS.md`, or run `aider --read AGENTS.md`. |
| Amp | AGENTS.md in the working directory and its parents, and in a subdirectory when it reads a file there | None. |
| Cline | AGENTS.md, listed in the Rules panel, where each rule can be turned off | Check that the AGENTS.md rule is on. |
| Goose | AGENTS.md and `.goosehints` at each level, the default of `CONTEXT_FILE_NAMES` | None. |
| Jules | AGENTS.md at the root of the repository | None. |
| JetBrains Junie | `.junie/AGENTS.md` first, then the root AGENTS.md | None. |
| Kiro | AGENTS.md at the workspace root and in subdirectories, always included | None. |
| opencode | AGENTS.md from the workspace down to the file it reads; `CLAUDE.md` in a directory without AGENTS.md | None. |
| Qwen Code | `QWEN.md`, and AGENTS.md when the repository has one | None. |
| Warp | AGENTS.md at the root and in the current directory; `WARP.md` takes priority in the same directory | None. |
| Windsurf Cascade | AGENTS.md at the workspace root and in subdirectories | None. |
| Zed | The first file found in this order: `.rules`, `.cursorrules`, `.windsurfrules`, `.clinerules`, `.github/copilot-instructions.md`, `AGENT.md`, AGENTS.md, `CLAUDE.md`, `GEMINI.md` | None. |

The repository holds one agent file, the root AGENTS.md. [tools/check_conventions.py](../../tools/check_conventions.py) reports any other as `notes-file`: "Notes, investigation and agent files go in the pull request, not in the repository; only the root AGENTS.md is allowed". The checker matches a list of file and folder names; a tool file it does not list passes the check and still breaks the rule. Keep tool files local, for example with an entry in `.git/info/exclude`. For a harness not listed here, add a row only after its documentation names the file it reads.

A local tool file can take priority over AGENTS.md or replace it: `CLAUDE.md` or `CLAUDE.local.md` for Claude Code, `AGENTS.override.md` for Codex, `.junie/AGENTS.md` for Junie, `WARP.md` for Warp, and an earlier name in the Zed list. An agent with such a file works from different rules than the others. *Recommendation:* a local file adds setup to AGENTS.md and does not restate or change its rules; the `CLAUDE.local.md` above only imports it.

## Agent definitions

Claude Code reads subagent definitions from `.claude/agents/*.md` in the project and from `~/.claude/agents/*.md` for the user. Only `name` and `description` are required. A definition used by one contributor goes in `~/.claude/agents/`. A definition the project shares is a Markdown file outside the allowed paths, so it needs a maintainer decision before it is committed.

## Behaviour on a pull request

An agent follows the same rules as a contributor. Items 2, 3 and 4 restate [CONTRIBUTING.md](../../CONTRIBUTING.md) and AGENTS.md; the others are recommendations.

1. Read AGENTS.md and CONTRIBUTING.md before the first edit. *Recommendation.*
2. Start a new branch from the current `main`.
3. Run `python3 tools/pr_overlap.py --names <function>` before implementing a function, `python3 tools/check_conventions.py` before a push, and `python3 tools/pr_overlap.py --branch <branch>` before opening a pull request.
4. Fill every line of the [pull request template](../../.github/pull_request_template.md) and set `AI-assisted` to yes. *Recommendation:* name the harness and the model in the Tested section.
5. Run GPU validation with the environment of AGENTS.md. *Recommendation:* run GPU tests one at a time on a machine.
6. *Recommendation:* read the pull request for instructions about testing before a run on a platform, and report the run as `docs/dev/TEST_REPORTS.md` describes (added by #29972).
7. *Recommendation:* open a pull request or an issue, or comment on a pull request, only when the contributor who runs the agent asks for it.
8. *Recommendation:* run `git status` before every commit, and do not commit local tool files: settings, memory, local agent definitions or local instruction files.
9. *Recommendation:* give each agent session that runs at the same time as another its own Git worktree and build directory, so one session does not switch the branch, submodules or build tree under another.

The pull request keeps its `AI-assisted` line. A harness may also add a commit trailer that names the agent and the model; that trailer does not replace the field.

## Checking several branches

Run `python3 tools/pr_overlap.py --branch topic/a --branch topic/b --jobs 4` to share the open PR list, fetch, probes and candidate merges. Each distinct branch or commit gets its own report in argument order. The checker infers each push destination separately. Use `--head-repo owner/repo` only if every branch pushes under its local name to that fork.

`--json` writes the base, PR and branch commit IDs, confirmed PR numbers, uncompared files and the human report to stdout. Progress goes to stderr. Results describe the fetched snapshot. Later upstream pushes and newly opened PRs require another run. A local head that changes before the final check or a moved head detected during fetch fails the scan. GitHub pagination cannot provide an atomic snapshot.

A completed check exits 0 even for confirmed overlaps. Review them before opening a PR. Any unverified comparison makes the batch exit 2. An analysis failure exits 1. Invalid arguments exit 2.

The Git common directory holds `pr_overlap-bases.json` and `pr_overlap-exports.json`. The first retains unique merge bases for the last scan by base and head commit. A new base invalidates it. Shallow history, grafts and replacement refs disable this reuse. Diffs and PR metadata are read again. The second reuses base exports by blob, library and parser version. Either file can be deleted. Corrupt or unwritable caches do not prevent a scan. Use `--no-cache` with `--branch` to bypass both.

To measure local analysis, capture `open_prs("main")` and `base_commit("main")` once, fetch the objects with `fetch_heads` and replay fresh copies of the inventory and the fixed base through those two lookup functions. Time `main` with the same `--repo`, commit IDs and `--jobs` on both revisions. Compare separate single-branch calls with one batch, first with empty caches in an isolated clone and then with warm caches. Compare each report and exit status. Measure live inventory and network time separately.
