# AGENTS.md

## Non-Negotiables

- **`master` (`weasel-master/`) is read-only** and tracks `upstream/master` (`rime/weasel`). Never edit, commit, or build in-source there.
- **`self-main` (`weasel-self-main/`)** is the personal integration branch. Develop new features/fixes in a dedicated sibling worktree branch, keep commits atomic, and merge into `self-main`.
- **Never push to `upstream`**.
- **Verify against source code**: do not guess Win32/TSF/IPC/Rime behavior or build flags.

## Reference Docs (`docs/`)

- [docs/workflow.md](docs/workflow.md) — bare-worktree layout, `master` vs `self-main` branching, atomic commits, and upstream syncing.
- [docs/architecture.md](docs/architecture.md) — subsystem boundaries (`WeaselTSF`, `WeaselIPC`/`WeaselIPCServer`, `WeaselServer`/`RimeWithWeasel`, `WeaselUI`) and performance / IPC serialization invariants.

## Project Skills (`.agents/skills/`)

- [weasel-build-package](.agents/skills/weasel-build-package/SKILL.md) — configure dependencies (`librime`, Boost 1.84.0), build x64/Win32 Release with VS 2022, and package an NSIS installer (`output\archives\weasel-*-installer.exe`).
