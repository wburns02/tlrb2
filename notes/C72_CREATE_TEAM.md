# C72. Create a team: design and locked contract (2026-10-15)

Status (2026-12-03): C72a (Python reference) and C72b (C port, CTEAM.EXE) are built and merged; C72c (UI) and
C72d (rig season run) are open. Section "Contract" is locked: the build tasks
(C72a to C72d) paste their slice of it verbatim and may not change it without a new
dated revision of this file.

## Goal

From inside the game (DYNASTY > CREATE A PLAYER's CREATE.EXE, a new first screen), the
user adds one new franchise to the current league: name, abbreviation, colours, a park, a
full 40-man roster. The next season (or the current one, if no game has been played yet)
schedules and plays it like any other team. No outside tool run is needed, per Will's
"avoid building outside the game" rule.

## What we already own

- MAJ team slots: per league block (S = 0x21d AL, 0x758c NL) slot = division*8 + i. Stock
  uses i = 0..6, so slot 7 (East) is free in each league; slot 15 is the hidden ALL STARS
  entry in the 2-division layout and is NOT free (FORMATS.md, C46 notes).
- Expansion writers: tools/lahman/build_season.py add_expansion (1993, NL slots 6 and 14)
  and add_expansion_1998 (NL slots 7 and 15). Both copy a neighbouring V20, rename the
  header (+0 name, +16 abbr), write the MAJ entry (name, abbr, stem: the UTIL NEW TEAM
  fields) and bump the division count at S + 0x298 + d and 0x20e + 3 + d.
- Rosters: m4/team_fill.py fill_image(image, season_year, rng, rookie_gen) fills every
  vacant slot from the RookieGen at the league's grade; rosters.repair keeps the header
  lists (staff, lineup, defence, bench, reserve) valid. Both have C ports (rosters_c,
  create_c).
- Faces 30..96, ratings.py (9 formulas + salary), parkgen and the stadium reference.
- C71 (2026-10-15, rig): the engine packs a league's teams into 16 indexes
  (teamids.slot_to_engine). 3 divisions: division d slot i maps to index 5*d + i, so a division
  holds at most 5 teams and index 15 is the hidden ALL STARS entry. 2 divisions: index = slot,
  slot 15 is ALL STARS, so division 0 can hold 8 (slots 0..7) and division 1 at most 7. A league
  holds at most 15 teams in either layout. The Lahman 1998 build (NL 5/5/6) put HOU at index 15
  and hung at APRIL 1; the 1997 control (5/4/5) played a full season.

## Contract (locked)

1. Slot. (revised 2026-10-15 after C71) The division capacity is 5 in a 3-division league
   (0x20d = 3) and 8 for division 0, 7 for division 1 in a 2-division league. The new team takes
   slot d*8 + count(d) for the first division d, AL before NL and lower d first, whose count is
   under its capacity. None: the screen shows LEAGUE FULL and writes nothing. Slot 15 is never
   used.
2. Stem. The first of clasXlYN (X = a or n by league, Y = e for division 0, w otherwise,
   N = 1..9) whose <league dir>/<STEM upper>.V20 does not exist and which no MAJ entry uses.
   None: LEAGUE FULL.
3. Header. The V20 is a copy of the division's slot 0 team file with: +0 name (16 B, upper
   case A-Z, space, '.', NUL padded, 1..15 chars), +16 abbr (2..3 chars A-Z), the stadium
   byte (+19) and the colour bytes set from the form (the colour offsets are not decoded
   yet: C72a starts with a rig diff of UTIL Team Colors and pins them here in a dated
   revision before any code), every roster record (slots 0..79)
   zeroed, then the header lists rebuilt by rosters.repair on the filled roster.
4. Roster. fill_image(image, season_year, Rng(seed), RookieGen) over the empty image fills
   all 40 roster slots (16 pitchers, 24 batters by team_fill's priority order). seed is the
   CREATE session seed (the same LCG as C37), so a run is reproducible.
5. MAJ. Name (16 B), abbr and stem written to the slot's entry exactly as add_expansion
   does; the division count for that division +1. Every other MAJ byte stays as it was.
6. TEAMID.DAT. When the league has one, the new team gets the next unused stable id
   (0..31; ids are never reused, team id 0 is valid, never a sentinel) appended per the
   teamids format. HISTORY.DAT is not touched: the team enters history from its first
   recorded season.
7. Timing. Allowed only when the current season has no game played (MAJ day = 0) or from
   the offseason before launch. Otherwise the screen shows SEASON UNDER WAY and writes nothing.
8. Write order. V20 first, then TEAMID.DAT, then the MAJ last (the MAJ is what makes the
   team visible), so a crash leaves at most an unreferenced V20.
9. Both ports. create.py is the reference; create_c matches it byte for byte (file parity
   tests over the V20, MAJ and TEAMID.DAT bytes). C89, no new array over 2 KB.

### Revision 2026-12-03 (K1: colour offsets pinned, two rule 3 errors corrected)

No rig diff was needed: the colour block was decoded and rig-proved on 2026-10-07 (notes/FORMATS.md, V20 header,
"TEAM COLORS"; Edit Team Colors writes all 48 B on a swatch click) and has an accessor pair in tools/v20.py
(`Team.colors()`, `Team.set_colors(main, accent)`, `H_COLOR = 44`). Rule 3 of the original contract is replaced by:

3. Header. The V20 is a copy of the division's slot 0 team file (via tools/v20.py `Team`) with:
   - +0 name, 14 B field, 1..13 upper case chars A-Z, space, '.', NUL padded (`Team.set_name`; the earlier text said
     16 B and 1..15 chars, which is wrong: +14..+15 is the league code "cl" and stays as copied). The MAJ entry
     name is 16 B but carries the same name, so the form limit is 13 chars for both;
   - +16 abbr, 3 B field, 2..3 chars A-Z, NUL padded (`Team.set_abbr`);
   - +19 stadium STEM, 8 B NUL padded, e.g. 'grass', 'ASTRO' (`Team.set_stadium`; the earlier text said "stadium
     byte", which is wrong: it is the 8 B stem of STADIUMS/<STEM>.CFG, bytes after the NUL are stale);
   - +44..+91 colours: main colour 8 shades x (r,g,b) at +44 (24 B), accent colour 8 shades at +68 (24 B), VGA 6 bit
     values 0..63, light to dark (`Team.set_colors`; `v & 63` is applied). The form carries two 8-shade ramps;
   - every roster record (slots 0..79) zeroed, then the header lists rebuilt by rosters.repair on the filled roster.
   - +38 wins and +39 losses are set to 0 (the copied slot 0 team may carry a record). Every other header byte
     stays as copied from the slot 0 file.

Rules 1, 2 and 4 to 9 are unchanged.

### Revision 2026-12-03 (K2: replace-a-team made consistent with C12.3 and C69)

The v1 build plan says "the slot and stem stay, TEAMID.DAT gives the slot a new stable id". That cannot hold:
C12.3 resolves a team's id as the LOWEST k whose entry equals its stem and entries are never cleared or rewritten, so a
team that keeps the stem keeps the old id and inherits the old franchise's history. v1 therefore changes the stem. The
v1 contract, replacing rules 1, 2, 5, 6, 7, 8 for REPLACE mode (rules 3 as revised above, 4 and 9 unchanged; the ADD mode
text stays for the later task):

1. Target. form['replace'] = (L, slot) of an existing MAJ team (a `teamids.maj_teams` entry). The slot and the division
   counts never change. Anything else: status `no-team`.
2. Stem. The first of clasXlYN (X = a or n by league, Y = e for division 0 and w otherwise, N = 1..9) such that
   `<STEM>.V20` does not exist in the league dir (any case), no MAJ team uses the stem and NO TEAMID.DAT entry equals it
   (a retired franchise's stem must never match again). None: status `no-stem`. The old team's V20 stays on disk
   unreferenced and untouched.
3. (rule 3 of the K1 revision.)
5. MAJ. Slot L, slot: name (16 B at S+0x0f+16*slot, upper case, NUL padded), abbr (3 B at S+0x18f+3*slot), stem (8 B at
   S+0x1d7+8*slot, NUL padded). Every other MAJ byte stays as it was.
6. TEAMID.DAT. The league's table if it exists, else `teamids.make_table(MAJ before the change)` (every current team keeps
   its engine id; this is what ROSTERS /EXPAND does). The new team gets the lowest k, in the league's half (AL 0..15, NL
   16..29; 30 and 31 are ALLSTAR), whose entry is unused (first byte NUL). The entry is the new stem. No such k: status
   `no-id` and nothing is written. The replaced team keeps its entry, so its history stays under its old id. HISTORY.DAT
   is not touched.
7. Timing. The MAJ day byte (0x20a) must be 0 (generated schedule start), 7 (stock new season set up) or 0xf3 (season
   over, the offseason). Any other day: status `season-under-way`.
8. Release. Every named record of the replaced team's roster half (slots 0..39, with its season-half twin) goes to the
   free-agent pools exactly as C69 does (create.release_slot's pool search: POOL1..POOL4 in order, a pool file of the wrong
   size is skipped, a missing one starts from `rosters.pool_blank`, pitchers take pool slots 0..15 and batters 16..39,
   the lowest free slot first, `write_pair`, pool years 0). If the pools cannot hold all of them: status `pool` and
   nothing is written.
9. Write order. New V20, then TEAMID.DAT, then the MAJ, then the pool files. A crash before the MAJ leaves the old team
   live and at most an unreferenced V20 and a TEAMID.DAT entry. A crash between the MAJ and the pools loses the
   released players (they stay in the unreferenced old V20) but never duplicates a player.
10. Season year for the rookies: the byte 21 of the template team's first named record (create.year_byte), default 123.
11. Result. `create_team(league_dir, form, seed)` returns a dict with `status` ('ok' or one of the codes above, or
    `bad-form` for an invalid form or `no-league` for a missing or short MAJ), and on ok also `stem`, `id`, `slot`,
    `league`. form = {'replace': (L, slot), 'name', 'abbr', 'stadium' (stem, 1..8 chars of A-Z a-z 0-9, default 'grass'),
    'main', 'accent' (8 (r,g,b) triples each)}. The abbr must be unique among the league's teams; a name or abbr already in
    use is `bad-form`.

### Revision 2026-12-03 (K2b: roster fill and header lists corrected)

Two statements of the locked contract cannot be built as written. Corrections (the Python reference
tools/m4/create_team.py implements these; the C port matches it):

- Rule 3 / 4, template. The new V20 starts from the REPLACED team's own V20 (not slot 0 of a division): all 80
  records zeroed, then name, abbr, stadium, colours and record (0 wins, 0 losses) set per the K1 revision. Every other
  header byte stays as copied.
- Rule 4, fill. `team_fill.fill_image` on an all-empty image assigns ladder positions in vacancy order, which puts
  catchers into pitcher slots 8..15. It is replaced by `fill_empty`: slots 0..15 are pitchers (position code 0), slots
  16..39 batters. The first 10 batter codes are BATTER_LADDER = C, C, 1B, 2B, 3B, SS, LF, CF, RF, LF = (1, 1, 2, 3, 4,
  5, 6, 7, 8, 6). The other 14 batters each take one RNG draw, code = BAT_REM[draw % 12], BAT_REM = team_fill.REM_TABLE[8:]
  (the C20 remainder shares without the pitchers). All 14 position draws come first, then one rookie per slot in slot
  order (rookie = RookieGen.make(code, season_year), byte 31 low nibble forced to the code); the season twin (record
  40 + slot) is the same bytes with the season stat bytes zeroed (as team_fill.fill_image).
- Rule 3, header lists. `rosters.repair` needs unchanged same type reserves and cannot work on a fully new roster; the
  lists (staff, lineup, defence, bench, reserves) are built by `rosters.depth_rebuild(image)`, the AI team rebuild.
- Rule 11, name and abbr. Duplicate check is strict over every MAJ team of both leagues, the replaced team included
  (a form that keeps the old name or abbr is `bad-form`). Status check order: no-league, bad-form, no-team,
  (duplicate name or abbr: bad-form), season-under-way, no-stem, no-id, pool.
- Rule 11, optional argument `anms_dir=None` selects the face animation directory (`rookies.load_faces`).

### Revision 2026-12-03 (K2c: clarifications after the K1 read)

- Numbering. In the K1 and K2 revisions "rule N" means that revision's own list. K2b supersedes the K1 rule 3 text
  "a copy of the division's slot 0 team file" and "header lists rebuilt by rosters.repair". The original rule 9 (both
  ports) is kept as rule 12 of the K2 list. K2b supersedes rule 4 (the fill) for an all-empty image.
- Rule 10, season year. The year byte is read with create.year_byte from the replaced team's V20 image as read from
  disk (zero padded to 11735 B when short), BEFORE its records are zeroed. A missing or empty first record gives the
  default 123.
- Header bytes copied on purpose. +108 (last day aged), +109 (streak), the GM profile (+237) and the strategy bytes
  are inherited from the replaced team. +110 is reset by depth_rebuild. Whether Start New Season resets +108 is not
  known from the repo: open rig question for C72d.
- Status codes. A malformed or absent `replace` pair is `bad-form`; a well formed pair that is not a maj_teams entry,
  or whose V20 is missing, is `no-team`. TEAMID.DAT is used as is when it is 256 B (an unmapped current team is not
  repaired); when it is missing or not 256 B a table is built with teamids.make_table(maj).

## Build plan (each a normal tiered-build-loop task with its own holdout)

v1 is REPLACE A TEAM (open question 1): the user picks the team to replace, the slot and stem
stay, TEAMID.DAT gives the slot a new stable id (the old franchise's history stays under its old
id), and the replaced team's players go to the free-agent pool (C69's release path) before the
new roster is filled.

- C72a: create_team(league_dir, form, seed) in Python (rules 1 to 8), no UI, plus tests.
- C72b: the C port of C72a with file parity.
- C72c: the CREATE.EXE NEW TEAM screen: name and abbr typing (C10's name entry), colour
  pair picker over the palette, stadium cycle, CREATE, then the existing player screens on
  the new team.
- C72d: rig proof. A fresh league plus one created team plays a full season and its
  playoffs on the dedicated rig install, roll check clean.

## Open questions (for Will)

1. Answered by C71 (rig, 2026-10-15): GENERATED needs an even team count per league and the
   engine caps a division (5 with 3 divisions; 8 and 7 with 2) and a league (15). A stock league
   (14 a league) has one free place a league at most, so ADDING one team always leaves a league
   odd and unschedulable, and adding a pair to one league does not fit. Adding is blocked until
   the GENERATED even-count check is reverse engineered (C71 follow-up). Recommendation, adopted
   for v1 below: REPLACE A TEAM. The created franchise takes over an existing slot (its V20 is
   rewritten per rules 3 and 4, the MAJ entry renamed per rule 5, the stem kept), so counts never
   change and it schedules today. Rules 1, 2 and 7 then apply only to the later ADD mode.
2. Logo and uniform drawing are not decoded. A created team shows the default logo. Fine
   for v1?
3. Expansion draft from the other 27 teams' unprotected players, instead of an all-rookie
   roster? It is a separate later task either way (needs a protect-list UI).
