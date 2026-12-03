#!/usr/bin/env python3
"""C72a: create_team(league_dir, form, seed), the Python reference of REPLACE A TEAM.

The contract is notes/C72_CREATE_TEAM.md: "Contract (locked)" as revised 2026-12-03 (K1: header
fields, K2: replace mode, K2b: roster fill and header lists). One team of the league is replaced by
a new franchise: new name, abbreviation, stadium, colours and a generated 40 man roster. The old
team's players go to the free agent pools (C69), the new team gets a new stem and a new stable
TEAMID.DAT id, the slot and the division counts never change.

Nothing is written unless every check passes. Write order: new V20, TEAMID.DAT, the MAJ, then the
pool files (rule 9).
"""
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
for _p in (os.path.dirname(HERE), HERE):
    if _p not in sys.path:
        sys.path.insert(0, _p)

import rollover  # noqa: E402
import rookies  # noqa: E402
import rosters  # noqa: E402
import statline  # noqa: E402
import teamids  # noqa: E402
import team_fill  # noqa: E402
import v20  # noqa: E402
from create import (IMAGE_LEN, HEADER_LEN, RECORD_LEN, ROSTER_SLOTS, PITCHER_SLOTS,  # noqa: E402
                    MAJ_MIN_LEN, year_byte, pool_path)
from dynview import v20_path, ascii_upper  # noqa: E402

DAY_OFF = 0x20a
DAYS_OK = (0, 7, 0xf3)
NAME_MAX = 13
STEM_FREE_N = range(1, 10)
BATTER_LADDER = (1, 1, 2, 3, 4, 5, 6, 7, 8, 6)     # C, C, 1B, 2B, 3B, SS, LF, CF, RF, LF
BAT_REM = team_fill.REM_TABLE[8:]                  # C20 remainder shares without the pitchers (12)
NAME_RE = re.compile(r'^[A-Z .]{1,13}$')
ABBR_RE = re.compile(r'^[A-Z]{2,3}$')
STADIUM_RE = re.compile(r'^[A-Za-z0-9]{1,8}$')


def _bad(status):
    return {'status': status}


def _valid_ramp(ramp):
    try:
        if len(ramp) != 8:
            return False
        for rgb in ramp:
            if len(rgb) != 3:
                return False
            for v in rgb:
                if isinstance(v, bool) or not isinstance(v, int):
                    return False
    except TypeError:
        return False
    return True


def check_form(form):
    """The normalised form dict or None when the form is invalid (status bad-form)."""
    if not isinstance(form, dict):
        return None
    rep = form.get('replace')
    try:
        L, slot = rep
    except (TypeError, ValueError):
        return None
    if isinstance(L, bool) or isinstance(slot, bool) or not isinstance(L, int) \
            or not isinstance(slot, int):
        return None
    name, abbr = form.get('name'), form.get('abbr')
    if not isinstance(name, str) or not NAME_RE.fullmatch(name) or not name.strip(' '):
        return None
    if not isinstance(abbr, str) or not ABBR_RE.fullmatch(abbr):
        return None
    stadium = form.get('stadium', 'grass')
    if not isinstance(stadium, str) or not STADIUM_RE.fullmatch(stadium):
        return None
    main, accent = form.get('main'), form.get('accent')
    if not _valid_ramp(main) or not _valid_ramp(accent):
        return None
    return {'L': L, 'slot': slot, 'name': name, 'abbr': abbr, 'stadium': stadium,
            'main': [tuple(t) for t in main], 'accent': [tuple(t) for t in accent]}


def _cstr(b):
    return bytes(b).split(b'\0', 1)[0]


def _stem_candidates(L, slot):
    x = 'a' if L == 0 else 'n'
    y = 'e' if slot < 8 else 'w'
    return ['clas%sl%s%d' % (x, y, n) for n in STEM_FREE_N]


def fill_empty(image, season_year, rng, rookie_gen):
    """Fill an image whose 80 records are all empty: slots 0..15 get pitchers (code 0), slots 16..39
    batters. The batter codes are the team_fill ladder without the pitcher and the DH rungs
    (BATTER_LADDER), then one draw per remaining batter, code = BAT_REM[draw % 12] (the C20 remainder
    shares with the pitchers removed). All 14 position draws come first, then one rookie per slot in
    slot order (roster half = the record with the C11 ratings-implied stat line, statline.fill, which draws
    nothing; season half = the same record with every statline.SEASON_STAT_BYTES byte zeroed, as
    create.season_half). Returns the 40 codes."""
    codes = [0] * PITCHER_SLOTS + list(BATTER_LADDER)
    while len(codes) < ROSTER_SLOTS:
        codes.append(BAT_REM[rng.draw() % len(BAT_REM)])
    for slot, code in enumerate(codes):
        rookie = bytearray(rookie_gen.make(code, season_year))
        rookie[31] = (rookie[31] & 0xF0) | (code & 0x0F)
        statline.fill(rookie)                       # C11: the line the ratings imply, not the C4 placeholder
        twin = bytearray(rookie)
        for off in statline.SEASON_STAT_BYTES:
            twin[off] = 0
        base = HEADER_LEN + slot * RECORD_LEN
        image[base:base + RECORD_LEN] = rookie
        image[base + 40 * RECORD_LEN:base + 41 * RECORD_LEN] = twin
    return codes


def _plan_pools(league_dir, old_image, template_image):
    """In memory release of every named roster slot of old_image: [(path, image)] of the pool
    files that changed, or None when the pools cannot hold everyone (create.release_slot's search:
    POOL1..4 in order, a wrong size file is skipped, a missing one starts from rosters.pool_blank,
    pitchers take pool slots 0..15 and batters 16..39, lowest free slot first)."""
    pools = []                                  # [path, image, changed]
    for n in (1, 2, 3, 4):
        p = pool_path(league_dir, n)
        if os.path.isfile(p):
            if os.path.getsize(p) != IMAGE_LEN:
                continue
            with open(p, 'rb') as fh:
                pools.append([p, bytearray(fh.read()), False])
        else:
            pools.append([p, rosters.pool_blank(bytearray(template_image)), False])
    for s in range(ROSTER_SLOTS):
        if not old_image[HEADER_LEN + RECORD_LEN * s]:
            continue
        rng_ = range(PITCHER_SLOTS) if s < PITCHER_SLOTS else range(PITCHER_SLOTS, ROSTER_SLOTS)
        done = False
        for pool in pools:
            for ps in rng_:
                if not pool[1][HEADER_LEN + RECORD_LEN * ps]:
                    rosters.write_pair(pool[1], ps, rosters.copy_pair(bytearray(old_image), s))
                    rosters.write_pool_years(pool[1], ps, 0)
                    pool[2] = True
                    done = True
                    break
            if done:
                break
        if not done:
            return None
    return [(p, img) for p, img, ch in pools if ch]


def create_team(league_dir, form, seed, anms_dir=None):
    """Replace one team of the league (see the module doc). Returns {'status': 'ok', 'stem', 'id',
    'slot', 'league'} or {'status': code}, code in no-league, bad-form, no-team, season-under-way,
    no-stem, no-id, pool. Nothing is written for any code but ok."""
    majs = sorted(glob.glob(os.path.join(league_dir, '*.MAJ')))
    if not majs:
        return _bad('no-league')
    try:
        with open(majs[0], 'rb') as fh:
            maj = bytearray(fh.read())
    except OSError:
        return _bad('no-league')
    if len(maj) < MAJ_MIN_LEN:
        return _bad('no-league')
    f = check_form(form)
    if f is None:
        return _bad('bad-form')
    L, slot = f['L'], f['slot']
    teams_now = teamids.maj_teams(maj)
    target = [t for t in teams_now if (t[0], t[1]) == (L, slot)]
    if not target:
        return _bad('no-team')
    old_stem = target[0][2].rstrip(b'\0')
    old_path = v20_path(league_dir, old_stem)
    if old_path is None:
        return _bad('no-team')
    names = {ascii_upper(_cstr(maj[teamids.S[tl] + teamids.O_NAMES + 16 * ts:
                                   teamids.S[tl] + teamids.O_NAMES + 16 * ts + 16]).decode('latin-1'))
             for tl, ts, _ in teams_now}
    abbrs = {ascii_upper(_cstr(maj[teamids.S[tl] + teamids.O_ABBR + 3 * ts:
                                   teamids.S[tl] + teamids.O_ABBR + 3 * ts + 3]).decode('latin-1'))
             for tl, ts, _ in teams_now}
    if f['name'] in names or f['abbr'] in abbrs:
        return _bad('bad-form')
    if maj[DAY_OFF] not in DAYS_OK:
        return _bad('season-under-way')

    # stem
    table = teamids.load_table(league_dir)
    in_table = set()
    if table is not None:
        in_table = {e.rstrip(b'\0').lower() for e in table if e[:1] != b'\0'}
    used = {st.rstrip(b'\0').lower() for _, _, st in teams_now}
    stem = None
    for cand in _stem_candidates(L, slot):
        cb = cand.encode('latin-1')
        if cb in used or cb in in_table or v20_path(league_dir, cb) is not None:
            continue
        stem = cand
        break
    if stem is None:
        return _bad('no-stem')

    # stable id
    raw_table = _table_bytes(league_dir)
    new_table = bytearray(raw_table if raw_table is not None else teamids.make_table(maj))
    lo, hi = (0, 16) if L == 0 else (16, 30)
    k = None
    for cand_k in range(lo, hi):
        if new_table[8 * cand_k] == 0:
            k = cand_k
            break
    if k is None:
        return _bad('no-id')

    # the new image
    with open(old_path, 'rb') as fh:
        old_image = bytearray(fh.read(IMAGE_LEN).ljust(IMAGE_LEN, b'\0'))
    year = year_byte(old_image)
    pools = _plan_pools(league_dir, old_image, old_image)
    if pools is None:
        return _bad('pool')
    image = bytearray(old_image)
    image[HEADER_LEN:] = bytes(IMAGE_LEN - HEADER_LEN)
    team = v20.Team(bytes(image))
    team.set_name(f['name'])
    team.set_abbr(f['abbr'])
    team.set_stadium(f['stadium'])
    team.set_colors(f['main'], f['accent'])
    team.set_record(0, 0)
    image = bytearray(team.to_bytes())
    rng = rollover.Rng(seed)
    gen = rookies.RookieGen(rng, faces=rookies.load_faces(anms_dir))
    fill_empty(image, year, rng, gen)
    rosters.depth_rebuild(image)

    new_table[8 * k:8 * k + 8] = stem.encode('latin-1').ljust(8, b'\0')
    s0 = teamids.S[L]
    n0 = s0 + teamids.O_NAMES + 16 * slot
    a0 = s0 + teamids.O_ABBR + 3 * slot
    t0 = s0 + teamids.O_STEM + 8 * slot
    maj[n0:n0 + 16] = f['name'].encode('latin-1').ljust(16, b'\0')
    maj[a0:a0 + 3] = f['abbr'].encode('latin-1').ljust(3, b'\0')
    maj[t0:t0 + 8] = stem.encode('latin-1').ljust(8, b'\0')

    # writes: V20, TEAMID.DAT, MAJ, pools
    with open(os.path.join(league_dir, stem.upper() + '.V20'), 'wb') as fh:
        fh.write(bytes(image))
    tp = teamids.table_path(league_dir) or os.path.join(league_dir, teamids.TABLE_NAME)
    with open(tp, 'wb') as fh:
        fh.write(bytes(new_table))
    with open(majs[0], 'wb') as fh:
        fh.write(bytes(maj))
    for p, img in pools:
        with open(p, 'wb') as fh:
            fh.write(bytes(img))
    return {'status': 'ok', 'stem': stem, 'id': k, 'slot': slot, 'league': L}


def _table_bytes(league_dir):
    """The raw 256 B TEAMID.DAT, or None when it is missing or not 256 B."""
    p = teamids.table_path(league_dir)
    if p is None:
        return None
    with open(p, 'rb') as fh:
        b = fh.read()
    return b if len(b) == teamids.TABLE_SIZE else None
