# C72d: CREATE NEW TEAM on real DOS (command tail check)

Date 2026-12-03. Branch `burn/c72d-args` (base ec0b229). Held for Will: it changes the locked contract of
`notes/C72_CREATE_TEAM.md` (how CREATE hands arguments to CTEAM). Not merged.

## Result on base (D1): CREATE FAILED

Rig run (DOSBox-X, private Xvfb display, real DOS `system()`): `CREATE.EXE TEAMS\CLASSIC FONTS ANMS`, N on the
team list, 13 character name, 3 character abbreviation, both ramps at the widest setting. The footer reads
CREATE FAILED and no V20 or MAJ entry is written.

- Longest CTEAM line the form can produce: 244 bytes (234 after the program name). Two digit slot: 245.
- Shortest possible line (one character name, default ramps, no path beyond `TEAMS\X`): 201 bytes.
- So every NEW TEAM fails on DOS, not just the worst case.
- Control (`TPROBE.EXE`, a 16-bit probe built with the same compiler flags as CREATE): `system()` returns 0 for
  lines up to 123 bytes and -1 from 124 bytes. This is the COMMAND.COM tail limit of 127 minus the " /C " that
  `system()` prepends. Output in `evidence/d1_system_limit.txt` beside the stream report.
- Host tests cannot see this: gcc `system()` has no such limit.

## Fix: @file arguments (this branch)

- `create.c` `nt_create` writes `<league>\CTEAM.ARG` (one argument per line: league dir, seed, L, slot, name,
  abbr, stadium, main ramp, accent ramp, anms dir) and runs `CTEAM @<league>\CTEAM.ARG > <league>\CTEAM.OUT`.
  The line is about 50 bytes. The arg file is removed after the run.
- `create_team.c`: a single argument starting with `@` is read as the argument file (max 1024 bytes, 12
  arguments, CR LF or LF, last line may lack a newline). Anything else behaves as before, so the nine
  argument form still works for the host and the Python reference.
- `create.c` refuses (CREATE FAILED, nothing run) when the command is over `NT_CMD_MAX` (123 on Watcom, 1000
  on the host) or a name, abbreviation or stadium holds a control character (a newline would split an argument).
- Tests: `tools/m4/test_create_args_c.py` (12). Positive controls: the base `create_team.c` (git show of
  ec0b229) rejects the `@` form, and a host build with `NT_CMD_MAX=60` makes the worst-case create fail.

## Rerun on the fix (D2): TEAM CREATED

Same keys, same worst-case form (`evidence/d2_form.png`, `evidence/d2_result.png`). Footer reads TEAM CREATED.
`CLASALE4.V20`, `POOL1.V20` and `TEAMID.DAT` appear and `LEAGUE.MAJ` changes. No `CTEAM.ARG` or `CTEAM.OUT`
is left in the league directory.

## Found on the way

`tools/m4/rig/dynasty_gate.py` (line 91) and `web/deploy.sh` copy `CREATE.EXE` only. `CTEAM.EXE` is not
installed, so NEW TEAM fails in a real install for that reason as well, independent of the tail limit. A fix
needs CTEAM.EXE (untracked, built by `build_create_team.py`) added to the install step. Not done here.
