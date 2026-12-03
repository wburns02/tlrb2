# tlrb2 STATUS (2026-10-14, corrected 2026-10-15 01:50 CT)

Builder card: AGENTS.md. Project rules: CLAUDE.md. Contracts: notes/M4_CONTRACT.md.
Unverifiable claims are marked "(unverified)".

## Corrects an old claim
"M4 awaiting Will review" is stale. M4 (Dynasty mode) is built, merged to main, deployed to the browser build
and is in a numbered improvement loop (items C23..C59, one worktree and branch each). Nothing is blocked on a review.

## What is live
- Site: https://tlrb2.ecbtx.com answers HTTP 401 without credentials (curl, 2026-10-15). Auth is on, the host is up.
- Default branch: origin/main at `5ea5f49` (2026-10-15 09:23, "Merge C69: CREATE release to pool") before this
  lane's merge. It was `f9e861f` when this lane started and `e039f26` when the worktree was branched.
- Last deploy: `/mnt/nvme/tlrb2/work/improve5/deploy_c23.log` shows the 2026-10-14 22:30 CT deploy ending with
  "live ... serves b6d46c314030554c, 401 without auth"; the improve5 progress log records a later deploy at 00:30
  "through C46" (commit `f7016388` in that log). The local bundle `/mnt/nvme/tlrb2/web/site/tlrb2.jsdos` is dated
  2026-10-15 00:29. Which commit the host serves right now was not checked with credentials (unverified).
- Features on main (per `git log` and notes/M4_CONTRACT.md): DYNASTY menu on MAIN/BACK/MANAGE/UTIL, season history,
  Hall of Fame, leaders, milestones, awards, standings by division, playoffs and box scores (C23c), CREATE A PLAYER
  with point budget, auto-fill and random name (C31, C34, C37), player card postseason line (C26), 3-division realign,
  team ids (C12), Lahman 1998-2012 data (C46), rollover/offseason, 67 new faces, modern stadiums.
- Not shipped to the host yet: everything merged after the last deploy, including C30 (just merged), C29, C40 and C50
  if they landed after 00:30 (the progress log says "redeploy after this batch"). Treat main as ahead of live (unverified).

## In flight (2026-10-15 01:50)
Builders (GLM-Flash via Hive) and the brain/orchestrator work in per-item worktrees under `.claude/worktrees/`:
- Not yet merged to main: c53 (HoF position filter, tip `94de0e2`, gate round 2 running, 3 dirty files), c54
  (LEADERS active-only toggle, tip `07a954f`, merged with main, awaiting gate).
- Just merged: c30 (post-season leaders, `d0e6d0d`).
- Worktrees at the main tip with a task still open or just closed: c56 (DYNVIEW HISTORY row cursor, spec C56.md), c58,
  c59 (specs C58.md, C59.md). Older merged worktrees (c23b, c23c, c26..c29, c31, c34..c40, c44, c46, c50) remain on disk.
- Plans and per-round logs: `/mnt/nvme/tlrb2/work/improve5/` (`progress.md`, `plan*.md`, `tasks/`, `holdC*`).
- Do not touch these worktrees. This scaffolding lane (branch burn/scaffolding) only adds AGENTS.md, STATUS.md and
  `tools/m4/holdout/`.

## Known broken or rough
- Lint: `ruff.toml` (ruff default rules) plus a ratchet. `python3 tools/lint_ratchet.py` freezes the per-rule error
  counts in `tools/lint_baseline.json` (826 errors across tools and web, ruff 0.14.14: E702, E701, E402, F405, F401,
  E741 lead) and fails when any rule's count rises or a new rule appears. After fixing violations, lower the ceiling
  with `--update` (it refuses to raise). No CI in the repo. Wired as a git hook: `git config core.hooksPath scripts/hooks` (once per clone) runs it on every commit, and `tools/m4/test_lint_ratchet.py` covers the repo ceiling and the hook (skips when ruff is not installed; ruff.toml pins 0.14.x). No
  typecheck config.
- Fixed 2026-12-03: the `tools/m4/menu_patch.py` SyntaxWarning (invalid escape in the module docstring).
- DOS far-data budget: a 59 KB array broke DOS parity while the host build passed (240-entry cap passes). Specs now cap
  new C arrays at about 2 KB.
- C72 create a team (replace a team, 2026-12-03): C72a (Python reference `tools/m4/create_team.py`, merged 8ffa06a)
  and C72b (C port `tools/m4/create_team_c/create_team.c`, `CTEAM.EXE` built by `build_create_team.py`, byte parity
  tests in `test_create_team_c.py`, merged 885d9a4) are done. C72c (the NEW TEAM screen: N on the team list in
  `create.py`, `create_c/create.c` and CREATE.EXE, `/CTEAM:PATH` runs the create_team program, parity tests in
  `test_create_newteam_c.py`, path allowlist before `system()` tested in `test_create_c_pathsafe.py`) is done on the
  host build. Open: C72d (rig season run), which must also check one risk: on real DOS the CTEAM command tail is
  limited to about 127 bytes and the line carries two 24 value ramps, so CREATE may report CREATE FAILED. If it does,
  pass the ramps in an args file (a contract change).
  The contract in `notes/C72_CREATE_TEAM.md` carries revisions K1, K2, K2b, K2c.
  C72d result (2026-12-03): on real DOS (rig) NEW TEAM fails, the CTEAM line is 201 to 245 bytes and `system()` stops at
  123. Fix on branch `burn/c72d-args` (not merged, locked contract change): CREATE passes `@CTEAM.ARG`. Rig rerun shows
  TEAM CREATED. Also found: `dynasty_gate.py` and `web/deploy.sh` do not install CTEAM.EXE. See `notes/C72D_DOS_TAIL.md`.
  C72e (2026-12-03, branch `burn/c72e-install`, HELD for Will: stacked on the locked contract change `burn/c72d-args`):
  `dynasty_gate.INSTALL_EXES` and the `web/deploy.sh` loop now install CTEAM.EXE beside CREATE.EXE, with
  `tools/m4/rig/test_install_exes.py` (red at base). Rig run from a fresh install: NEW TEAM shows TEAM CREATED and a season runs to the end (6 min), but the first run found the
  created team 0-162 (C4 placeholder stat line, violates C11). Fixed in `create_team.py`, `create_team.c`, rebuilt `CTEAM.EXE`
  (`statline.fill` / `sl_fill`, season twin zeroed), test `test_create_team_statline.py` red at base. Rig rerun: the created team went 81-81.
- The merge helper `tools/m4/keepboth.py` now refuses dict, tuple and if-chain hunks and malformed markers (merged
  c112d45, 15 tests in `test_keepboth.py`). It normalises CRLF and raises on non-UTF-8 input.
- Full suite `python3 -m pytest -q -p no:cacheprovider tools/m4` (serial, 2026-10-15 13:21 on 5ea5f49 plus this
  lane's docs and holdout): 1381 passed in 290 s. Do not pass `-n`: the C build at collection races under xdist.
- Tests that need `/mnt/nvme/tlrb2` data, fonts, dosbox-x or Open Watcom skip when those are missing.

## Awaiting Will
- Redeploy: run `web/deploy.sh` after the current batch (needs `~/.config/tlrb2/deploy.env`; only the orchestrator or
  Will runs it). Then a browser walk of the new screens.
- Decide whether items C48 and C49 (release breaks header lists without depth_rebuild in C) and C51 (V20 reads in the
  C port) are worth building; the progress log defers them.
- Nothing else is known to be waiting on Will for this repo (unverified).
