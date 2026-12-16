# Documentation standard

## Where each kind of document lives

| Kind | File | Audience |
|---|---|---|
| Overview, performance, quick start | `README.md` | Everyone |
| Installation and tool guides | `docs/*.md` | Users |
| Command reference | `man/optima.1` | Users |
| API reference | Comments in `include/optima/*.h` | C++ developers |
| Evidence | `docs/verification.md`, `docs/results/` | Reviewers |
| Architecture, process, state | `memory/*.md` | Contributors and agents |
| User-visible changes | `CHANGELOG.md` | Everyone |

Each fact has one home. Other places link to it.

## Writing rules

- Lead with what the reader needs to do or know. Short sentences, plain words, no marketing.
- Show the command, then its real output. Every command must run as printed from the stated directory.
- Every number carries hardware, conditions and the script or log it came from.
- Say "not verified" where that is true, and say what would verify it.
- Tables for facts that are looked up, prose for reasons.
- No personal paths, account names or third-party vendor names.

## What to document

| Change | Required text |
|---|---|
| Module or function | Header comment: purpose, units, ownership, failure behaviour, thread safety |
| Process or data flow | Mermaid diagram in `memory/architecture.md` |
| Dependency or tool | `docs/installation.md`: version, why, how to install per platform |
| Design decision | `handover_session.md`: decision, reason, alternative rejected |
| Test | What property it protects, in a comment above it |
| Research finding | `docs/results/`: method, raw log, conclusion, limits |
| Known problem | `todo.md` with an ID; a symptom and fix in the guide it affects |

## Diagrams

Mermaid in Markdown, so they diff and render on GitHub. One idea per diagram, at most about 15 nodes.

## Versions and changelog

- Semantic versioning. Until 1.0, a minor version may change the API or output bytes.
- `CHANGELOG.md` follows "Added, Changed, Fixed". Changes of output bytes are called out.
- Guides name the tool versions they were tested with.

## Review checklist

- [ ] Commands were run, links resolve, the manual page passes `mandoc -T lint`.
- [ ] The text matches the current behaviour, not the plan.
- [ ] Nothing is stated twice in different words.
- [ ] `mindmap.md` still points to the right places.
