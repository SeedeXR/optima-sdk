# Session start

Do this before changing anything. It takes a few minutes and prevents most wasted work.

## 1. Read, in this order

| # | File | Why | When |
|---|---|---|---|
| 1 | `memory/handover_session.md` (top entry) | What changed last, what is blocked | Always |
| 2 | `memory/todo.md` | What is open, with IDs | Always |
| 3 | `memory/mindmap.md` | Where things are | Always |
| 4 | `memory/agent_profile.md`, `memory/philosophy.md` | How to work and what wins in a trade-off | First session |
| 5 | `memory/instruction.md` | Build, test, code rules, release | Before editing code |
| 6 | `memory/architecture.md` | Modules, data flow, invariants | Before touching `src/`, `core/`, `CMakeLists.txt` |
| 7 | `memory/docs.md` | How documentation is written here | Before editing docs |
| 8 | `memory/project_context.md` | Goals and limits | When scope is in question |

For "where is X" or "what calls Y", query the knowledge graph before opening files:
`graphify query "<question>"` (rebuild it with `graphify update .`).

## 2. Check the live state

```bash
git status --short && git log --oneline -5
scripts/verify.sh --quick      # native build, all tests, CLI and package checks
```

Notes go stale. If a file here disagrees with the code, the code is right; fix the note.

## 3. You should be able to answer

- Which heap does `simplify` use, and how is it switched? (`--queue`, `PriorityQueueBackend`)
- Why is the library compiled with `-ffp-contract=off`? (byte-identical output everywhere)
- Why must the Lean core be linked into executables only? (thread-local offsets, `L1` in `todo.md`)
- Where does untrusted input enter? (`loadMesh`, `loadImage`, `parseJson`)
- What is proved and what is only tested? (`docs/verification.md`)

If not, read `memory/architecture.md` again.

## 4. Rules for the session

- **No invented facts.** Every number, flag or claim comes from a file you read or a command you
  ran in this session. Otherwise label it "not verified".
- **Token economy.** Search, then read only the range you need. Batch independent commands. Do not
  re-read a file you just wrote.
- **One goal at a time.** Pick IDs from `todo.md`; new findings become new IDs, not side quests.
- **End of session.** Run `scripts/verify.sh`, update `todo.md`, add an entry to
  `handover_session.md`, and update any document your change made wrong.
