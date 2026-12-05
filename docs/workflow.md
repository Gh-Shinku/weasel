# Branching & Worktree Workflow

This repository uses a bare-repo container (`weasel/.bare`) with sibling worktrees:

```text
weasel/
├── .bare/
├── .git
├── weasel-master/        # read-only mirror of upstream/master
├── weasel-self-main/     # personal main integration & release branch
└── weasel-<task>/        # per-task feature/fix worktree
```

## Branch Roles

- **`master`**: Always fast-forward synced with `upstream/master`. Never edit or build here.
- **`self-main`**: Aggregates all personal customizations and serves as the base for local builds.
- **Task branches**: Created per feature or fix in a sibling worktree:
  ```powershell
  # Personal feature/fix (based on self-main)
  git -C weasel worktree add --no-track -b <type>/<name> weasel-<task> self-main

  # Upstream-bound PR (based on upstream/master)
  git -C weasel worktree add --no-track -b <type>/<name> weasel-<task> upstream/master
  ```

## Merging & Cleanup

1. Split work into clean, atomic commits scoped by subsystem.
2. Merge the task branch into `self-main` (e.g. `git -C weasel/weasel-self-main merge --no-ff <branch>`).
3. Remove finished task worktrees only after confirming no uncommitted changes remain, then run `git -C weasel worktree prune`.
