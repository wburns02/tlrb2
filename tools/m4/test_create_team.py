#!/usr/bin/env python3
"""C72a create_team (tools/m4/create_team.py) tests. Run:
  python3 -m pytest -q tools/m4/test_create_team.py
Synthetic league in tmp_path: one MAJ, 7 team V20 files with full rosters, pools. Every refusal
test compares the whole directory byte for byte before and after (nothing may be written)."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import pytest

import create as cr
import create_team as ct
import rollover
import rookies
import rosters
import teamids
import v20

MAJ_SIZE = 59771
IMG = cr.IMAGE_LEN
HDR, REC = cr.HEADER_LEN, cr.RECORD_LEN
RAMP_A = [(8 * i, 10 + i, 63 - i) for i in range(8)]
RAMP_B = [(63 - 8 * i, 5, i) for i in range(8)]
# (league, slot) -> (stem, name, abbr)
TEAMS = {
    (0, 0): ('clasale1', 'ALPHA', 'ALP'),
    (0, 1): ('clasale2', 'BRAVO', 'BRA'),
    (0, 2): ('clasale3', 'CHARLIE', 'CHA'),
    (0, 8): ('clasalw1', 'DELTA', 'DEL'),
    (1, 0): ('clasnle1', 'ECHO', 'ECH'),
    (1, 1): ('clasnle2', 'FOXTROT', 'FOX'),
    (1, 8): ('clasnlw1', 'GOLF', 'GOL'),
}


def full_image(name, seed):
    img = bytearray(IMG)
    img[0:len(name)] = name.encode('ascii')
    img[14:16] = b'cl'
    img[16:19] = b'XXX'
    img[19:27] = b'grass\0\0\0'
    img[38], img[39] = 77, 85                       # a copied record that must be cleared
    img[111:237] = b'\xff' * 126
    rng = rollover.Rng(seed)
    gen = rookies.RookieGen(rng, faces=rookies.load_faces(None))
    ct.fill_empty(img, 100, rng, gen)
    rosters.depth_rebuild(img)
    return bytes(img)


def make_league(d, teams=TEAMS, day=0, nd=2, table=False):
    os.makedirs(d, exist_ok=True)
    maj = bytearray(MAJ_SIZE)
    maj[ct.DAY_OFF] = day
    maj[0x20d] = nd
    for i, ((L, slot), (stem, name, abbr)) in enumerate(sorted(teams.items())):
        s = teamids.S[L]
        n0 = s + teamids.O_NAMES + 16 * slot
        maj[n0:n0 + 16] = name.encode('ascii').ljust(16, b'\0')
        a0 = s + teamids.O_ABBR + 3 * slot
        maj[a0:a0 + 3] = abbr.encode('ascii').ljust(3, b'\0')
        t0 = s + teamids.O_STEM + 8 * slot
        maj[t0:t0 + 8] = stem.encode('ascii').ljust(8, b'\0')
        with open(os.path.join(d, stem.upper() + '.V20'), 'wb') as fh:
            fh.write(full_image(name, 11 + i))
    with open(os.path.join(d, 'LEAGUE.MAJ'), 'wb') as fh:
        fh.write(bytes(maj))
    if table:
        with open(os.path.join(d, 'TEAMID.DAT'), 'wb') as fh:
            fh.write(teamids.make_table(bytes(maj)))
    return d


def snap(d):
    out = {}
    for f in sorted(os.listdir(d)):
        with open(os.path.join(d, f), 'rb') as fh:
            out[f] = fh.read()
    return out


def form(**kw):
    f = {'replace': (0, 1), 'name': 'NEW TEAM', 'abbr': 'NTM', 'stadium': 'grass',
         'main': RAMP_A, 'accent': RAMP_B}
    f.update(kw)
    return f


@pytest.fixture
def league(tmp_path):
    return make_league(str(tmp_path / 'lg'))


def read_team(d, stem):
    with open(os.path.join(d, stem.upper() + '.V20'), 'rb') as fh:
        return bytearray(fh.read())


def check_lists(img):
    """The header lists of a full roster: 10 distinct pitchers, the batting orders over named distinct
    batters with positions 1..8 once (9 with the DH), bench and reserves named and disjoint."""
    named = {s for s in range(40) if img[HDR + REC * s]}
    staff = list(img[111:121])
    assert len(set(staff)) == 10 and all(s in named and s < 16 for s in staff)
    for dh in (0, 1):
        for vs in (0, 1):
            lo, po, bo = 122 + dh * 18 + vs * 9, 158 + dh * 18 + vs * 9, 194 + dh * 14 + vs * 7
            lineup = [s for s in img[lo:lo + 9] if s != 0xff]
            pos = list(img[po:po + 9])[:len(lineup)]
            assert len(lineup) == (9 if dh else 8)
            assert len(set(lineup)) == len(lineup) and all(s in named and s >= 16 for s in lineup)
            assert sorted(pos) == (list(range(1, 10)) if dh else list(range(1, 9)))
            for sl, q in zip(lineup, pos):
                if q != 9:                               # rebuilt for THESE players: each can play his spot
                    assert rosters.can_play(img[HDR + REC * sl:HDR + REC * (sl + 1)], q)
            bench = [s for s in img[bo:bo + 7] if s != 0xff]
            assert not set(bench) & set(lineup) and all(s in named and s >= 16 for s in bench)
    res = [s for s in img[222:237] if s != 0xff]
    assert len(set(res)) == len(res) and all(s in named for s in res)
    assert not set(res) & set(staff)


# ---------------------------------------------------------------- fill_empty
def test_fill_empty_shape():
    img = bytearray(IMG)
    rng = rollover.Rng(3)
    codes = ct.fill_empty(img, 100, rng, rookies.RookieGen(rng, faces=rookies.load_faces(None)))
    assert codes[:16] == [0] * 16
    assert codes[16:26] == list(ct.BATTER_LADDER)
    assert all(1 <= c <= 8 for c in codes[16:])
    for s in range(40):
        r, t = img[HDR + REC * s:HDR + REC * (s + 1)], img[HDR + REC * (s + 40):HDR + REC * (s + 41)]
        assert r[0] and t[0] and r[31] & 15 == codes[s]
        assert r[:23] == t[:23]
        assert t[23] == 0                                     # C11 line in the roster half, season games byte zeroed in the twin
    assert img[HDR + REC * 40 + 23] == 0


def test_fill_empty_reproducible():
    def run(seed):
        img = bytearray(IMG)
        rng = rollover.Rng(seed)
        ct.fill_empty(img, 100, rng, rookies.RookieGen(rng, faces=rookies.load_faces(None)))
        return bytes(img)
    first, again, other = run(9), run(9), run(10)
    assert first == again
    assert first != other


# ---------------------------------------------------------------- the happy path
def test_ok_result_and_v20(league):
    r = ct.create_team(league, form(), 5)
    assert r == {'status': 'ok', 'stem': 'clasale4', 'id': 3, 'slot': 1, 'league': 0}
    img = read_team(league, r['stem'])
    assert len(img) == IMG
    t = v20.Team(bytes(img))
    assert (t.name, t.abbr, t.stadium, t.league_code) == ('NEW TEAM', 'NTM', 'grass', 'cl')
    assert (t.header[38], t.header[39]) == (0, 0)
    assert t.colors() == ([tuple(c) for c in RAMP_A], [tuple(c) for c in RAMP_B])
    assert all(img[HDR + REC * s] for s in range(80))
    assert all(img[HDR + REC * s + 31] & 15 == 0 for s in range(16))
    assert all(img[HDR + REC * s + 31] & 15 != 0 for s in range(16, 40))
    check_lists(img)


def test_colour_values_are_masked_to_6_bits(league):
    big = [(200, 64, 127)] * 8
    r = ct.create_team(league, form(main=big), 5)
    t = v20.Team(bytes(read_team(league, r['stem'])))
    assert t.colors()[0] == [(200 & 63, 0, 63)] * 8


def test_deterministic_by_seed(tmp_path):
    outs = []
    for i, seed in enumerate((7, 7, 8)):
        d = make_league(str(tmp_path / ('l%d' % i)))
        r = ct.create_team(d, form(), seed)
        outs.append(snap(d))
        assert r['status'] == 'ok'
    assert outs[0] == outs[1]
    assert outs[0]['CLASALE4.V20'] != outs[2]['CLASALE4.V20']


def test_other_header_bytes_come_from_the_replaced_team(league):
    old = read_team(league, 'clasale2')
    r = ct.create_team(league, form(), 5)
    new = read_team(league, r['stem'])
    changed = {i for i in range(HDR) if old[i] != new[i]}
    allowed = (set(range(0, 14)) | set(range(16, 19)) | set(range(19, 27)) | {38, 39}
               | set(range(44, 92)) | set(range(111, 237)))
    assert changed <= allowed


def test_old_team_file_untouched(league):
    before = snap(league)['CLASALE2.V20']
    ct.create_team(league, form(), 5)
    assert snap(league)['CLASALE2.V20'] == before


# ---------------------------------------------------------------- MAJ
def test_maj_only_the_slot_entry_changes(league):
    before = snap(league)['LEAGUE.MAJ']
    ct.create_team(league, form(), 5)
    after = snap(league)['LEAGUE.MAJ']
    s = teamids.S[0]
    n0 = s + teamids.O_NAMES + 16
    a0 = s + teamids.O_ABBR + 3
    t0 = s + teamids.O_STEM + 8
    diff = {i for i in range(len(before)) if before[i] != after[i]}
    allowed = set(range(n0, n0 + 16)) | set(range(a0, a0 + 3)) | set(range(t0, t0 + 8))
    assert diff and diff <= allowed
    assert after[n0:n0 + 16] == b'NEW TEAM'.ljust(16, b'\0')
    assert after[a0:a0 + 3] == b'NTM'
    assert after[t0:t0 + 8] == b'clasale4'.ljust(8, b'\0')
    assert after[0x20d] == before[0x20d] and after[ct.DAY_OFF] == before[ct.DAY_OFF]


@pytest.mark.parametrize('day', [0, 7, 0xf3])
def test_allowed_days(tmp_path, day):
    d = make_league(str(tmp_path / 'lg'), day=day)
    assert ct.create_team(d, form(), 5)['status'] == 'ok'


@pytest.mark.parametrize('day', [1, 6, 8, 0x80, 0xf2, 0xf4, 0xff])
def test_season_under_way_writes_nothing(tmp_path, day):
    d = make_league(str(tmp_path / 'lg'), day=day)
    before = snap(d)
    assert ct.create_team(d, form(), 5) == {'status': 'season-under-way'}
    assert snap(d) == before


# ---------------------------------------------------------------- TEAMID.DAT
def test_table_made_from_the_maj_when_missing(league):
    maj = snap(league)['LEAGUE.MAJ']
    old = teamids.make_table(maj)
    r = ct.create_team(league, form(), 5)
    tab = snap(league)['TEAMID.DAT']
    assert len(tab) == 256
    assert r['id'] == 3                       # AL ids 0,1,2,8 in use, lowest free is 3
    assert tab[24:32] == b'clasale4'
    assert tab[:24] + tab[32:] == old[:24] + old[32:]
    assert tab[8:16] == b'clasale2'.ljust(8, b'\0')              # the replaced team's entry stays
    d = snap(league)['LEAGUE.MAJ']
    found = {k: st for k, _l, _s, st in teamids.teams(d, [tab[8 * k:8 * k + 8] for k in range(32)])}
    assert found[3].startswith(b'clasale4') and 1 not in found


def test_existing_table_is_extended_not_rewritten(tmp_path):
    d = make_league(str(tmp_path / 'lg'), table=True)
    tab = bytearray(snap(d)['TEAMID.DAT'])
    tab[8 * 5:8 * 5 + 8] = b'oldteam\0'                          # a retired franchise holds id 5
    open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(bytes(tab))
    r = ct.create_team(d, form(), 5)
    new = snap(d)['TEAMID.DAT']
    assert r['id'] == 3
    assert new[:24] == bytes(tab[:24]) and new[32:] == bytes(tab[32:])
    assert new[24:32] == b'clasale4'.ljust(8, b'\0')


def test_nl_ids_use_the_nl_half(league):
    r = ct.create_team(league, form(replace=(1, 1)), 5)
    assert r['status'] == 'ok' and r['id'] == 18 and r['stem'] == 'clasnle3'


def test_stem_skips_names_in_the_table(tmp_path):
    d = make_league(str(tmp_path / 'lg'), table=True)
    tab = bytearray(snap(d)['TEAMID.DAT'])
    tab[8 * 20:8 * 20 + 8] = b'clasale4'                          # a retired franchise used this stem
    open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(bytes(tab))
    assert ct.create_team(d, form(), 5)['stem'] == 'clasale5'


def test_stem_skips_existing_v20_any_case(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    open(os.path.join(d, 'ClasAle4.v20'), 'wb').write(b'x')
    assert ct.create_team(d, form(), 5)['stem'] == 'clasale5'


def test_stem_division_letter(league):
    assert ct.create_team(league, form(replace=(0, 8)), 5)['stem'] == 'clasalw2'


def test_no_stem(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    for n in range(4, 10):
        open(os.path.join(d, 'CLASALE%d.V20' % n), 'wb').write(b'x')
    before = snap(d)
    assert ct.create_team(d, form(), 5) == {'status': 'no-stem'}
    assert snap(d) == before


def test_no_id_when_the_half_is_full(tmp_path):
    d = make_league(str(tmp_path / 'lg'), table=True)
    tab = bytearray(snap(d)['TEAMID.DAT'])
    for k in range(16):
        if tab[8 * k] == 0:
            tab[8 * k:8 * k + 8] = (b'zz%d' % k).ljust(8, b'\0')
    open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(bytes(tab))
    before = snap(d)
    assert ct.create_team(d, form(), 5) == {'status': 'no-id'}
    assert snap(d) == before


# ---------------------------------------------------------------- pools
def pool_names(img):
    return [bytes(img[HDR + REC * s:HDR + REC * s + 20]) for s in range(80)]


def test_old_roster_goes_to_the_pool(league):
    old = read_team(league, 'clasale2')
    for s in range(80):
        old[HDR + REC * s + 141] = 3                 # years in the pool must be reset to 0
    open(os.path.join(league, 'CLASALE2.V20'), 'wb').write(bytes(old))
    ct.create_team(league, form(), 5)
    pool = bytearray(snap(league)['POOL1.V20'])
    assert len(pool) == IMG
    assert bytes(pool[0:14]).rstrip(b'\0') == b'FREE AGENTS'
    for s in range(40):
        slot = s                                 # an empty pool: the lowest free slot of the type
        want = bytearray(old[HDR + REC * s:HDR + REC * (s + 1)])
        want[141] = 0
        got = pool[HDR + REC * slot:HDR + REC * (slot + 1)]
        assert bytes(got) == bytes(want)
        twin_want = bytearray(old[HDR + REC * (s + 40):HDR + REC * (s + 41)])
        twin_want[141] = 0
        assert bytes(pool[HDR + REC * (slot + 40):HDR + REC * (slot + 41)]) == bytes(twin_want)


def test_pool_takes_the_lowest_free_slot_of_its_type(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    pool = bytearray(rosters.pool_blank(read_team(d, 'clasale1')))
    for s in (0, 1, 16, 17, 18):
        pool[HDR + REC * s] = ord('Z')
        pool[HDR + REC * (s + 40)] = ord('Z')
    open(os.path.join(d, 'POOL1.V20'), 'wb').write(bytes(pool))
    old = read_team(d, 'clasale2')
    assert ct.create_team(d, form(), 5)['status'] == 'ok'
    after = bytearray(snap(d)['POOL1.V20'])
    assert after[HDR + REC * 2:HDR + REC * 2 + 20] == old[HDR:HDR + 20]            # P1 -> pool slot 2
    assert after[HDR + REC * 19:HDR + REC * 19 + 20] == old[HDR + REC * 16:HDR + REC * 16 + 20]
    assert after[HDR + REC * 0] == ord('Z') and after[HDR + REC * 16] == ord('Z')


def test_second_pool_when_the_first_is_full_and_wrong_size_skipped(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    full = bytearray(rosters.pool_blank(read_team(d, 'clasale1')))
    for s in range(80):
        full[HDR + REC * s] = ord('Z')
    open(os.path.join(d, 'POOL1.V20'), 'wb').write(bytes(full))
    open(os.path.join(d, 'POOL2.V20'), 'wb').write(b'short')
    assert ct.create_team(d, form(), 5)['status'] == 'ok'
    files = snap(d)
    assert files['POOL1.V20'] == bytes(full) and files['POOL2.V20'] == b'short'
    assert len(files['POOL3.V20']) == IMG and files['POOL3.V20'][HDR] != 0


def test_pool_full_writes_nothing(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    full = bytearray(rosters.pool_blank(read_team(d, 'clasale1')))
    for s in range(80):
        full[HDR + REC * s] = ord('Z')
    for n in (1, 2, 3, 4):
        open(os.path.join(d, 'POOL%d.V20' % n), 'wb').write(bytes(full))
    before = snap(d)
    assert ct.create_team(d, form(), 5) == {'status': 'pool'}
    assert snap(d) == before


def test_pool_refusal_when_only_the_pitcher_half_is_full(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    full = bytearray(rosters.pool_blank(read_team(d, 'clasale1')))
    for s in range(16):
        full[HDR + REC * s] = ord('Z')
    for n in (1, 2, 3, 4):
        open(os.path.join(d, 'POOL%d.V20' % n), 'wb').write(bytes(full))
    before = snap(d)
    assert ct.create_team(d, form(), 5) == {'status': 'pool'}
    assert snap(d) == before


def test_vacant_old_slots_are_not_released(tmp_path):
    d = make_league(str(tmp_path / 'lg'))
    img = bytearray(read_team(d, 'clasale2'))
    for s in (3, 20):
        rosters.vacate(img, s)
    open(os.path.join(d, 'CLASALE2.V20'), 'wb').write(bytes(img))
    ct.create_team(d, form(), 5)
    pool = snap(d)['POOL1.V20']
    assert sum(1 for s in range(40) if pool[HDR + REC * s]) == 38


# ---------------------------------------------------------------- refusals
def test_no_league(tmp_path):
    d = tmp_path / 'empty'
    d.mkdir()
    assert ct.create_team(str(d), form(), 5) == {'status': 'no-league'}
    (d / 'X.MAJ').write_bytes(b'\0' * 100)
    assert ct.create_team(str(d), form(), 5) == {'status': 'no-league'}
    assert ct.create_team(str(tmp_path / 'missing'), form(), 5) == {'status': 'no-league'}


@pytest.mark.parametrize('kw', [
    {'name': 'new team'}, {'name': ''}, {'name': '   '}, {'name': 'A' * 14}, {'name': 'NEW-TEAM'},
    {'name': 5}, {'abbr': 'N'}, {'abbr': 'NTMX'}, {'abbr': 'ntm'}, {'abbr': 'N1M'},
    {'stadium': ''}, {'stadium': 'x' * 9}, {'stadium': 'bad/name'}, {'stadium': 'a b'},
    {'main': RAMP_A[:7]}, {'accent': None}, {'main': [(1, 2)] * 8}, {'main': [(1, 2, 'x')] * 8},
    {'replace': 3}, {'replace': (0,)}, {'replace': ('a', 1)}, {'replace': (True, 1)},
    {'name': 'ALPHA'}, {'name': 'FOXTROT'}, {'abbr': 'ALP'}, {'abbr': 'GOL'},
    {'name': 'NEW TEAM', 'abbr': 'BRA'},
])
def test_bad_form_writes_nothing(league, kw):
    before = snap(league)
    assert ct.create_team(league, form(**kw), 5) == {'status': 'bad-form'}
    assert snap(league) == before


def test_bad_form_not_a_dict(league):
    before = snap(league)
    assert ct.create_team(league, None, 5) == {'status': 'bad-form'}
    assert ct.create_team(league, [1, 2], 5) == {'status': 'bad-form'}
    assert snap(league) == before


@pytest.mark.parametrize('rep', [(0, 5), (0, 15), (1, 2), (2, 0), (0, 24), (0, -1)])
def test_no_team(league, rep):
    before = snap(league)
    assert ct.create_team(league, form(replace=rep), 5) == {'status': 'no-team'}
    assert snap(league) == before


def test_no_team_when_the_old_v20_is_missing(league):
    os.remove(os.path.join(league, 'CLASALE2.V20'))
    before = snap(league)
    assert ct.create_team(league, form(), 5) == {'status': 'no-team'}
    assert snap(league) == before


def test_stadium_default(league):
    f = form()
    del f['stadium']
    r = ct.create_team(league, f, 5)
    assert v20.Team(bytes(read_team(league, r['stem']))).stadium == 'grass'


def test_write_order_a_crash_before_the_maj_leaves_the_old_team_live(league, monkeypatch):
    real_open = open
    maj_before = snap(league)['LEAGUE.MAJ']

    def boom(path, mode='r', *a, **k):
        if 'w' in mode and str(path).endswith('.MAJ'):
            raise OSError('disk full')
        return real_open(path, mode, *a, **k)
    monkeypatch.setattr('builtins.open', boom)
    with pytest.raises(OSError):
        ct.create_team(league, form(), 5)
    monkeypatch.undo()
    files = snap(league)
    assert files['LEAGUE.MAJ'] == maj_before
    assert 'CLASALE4.V20' in files and 'TEAMID.DAT' in files
    assert 'POOL1.V20' not in files


REAL_SNAP = '/mnt/nvme/tlrb2/snaps/m3_end/TEAMS/CLASSIC'


if os.path.isdir(REAL_SNAP):
    def test_real_snapshot_copy(tmp_path):
        src = REAL_SNAP
        import shutil
        d = str(tmp_path / 'real')
        shutil.copytree(src, d)
        r = ct.create_team(d, form(replace=(0, 3)), 5)
        assert r['status'] == 'ok' and r['id'] == 7 and r['stem'] == 'clasale8'
        check_lists(read_team(d, r['stem']))
        maj = snap(d)['CLASSIC.MAJ']
        tab = snap(d)['TEAMID.DAT']
        ids = {k: st for k, _l, _s, st in teamids.teams(maj, [tab[8 * k:8 * k + 8] for k in range(32)])}
        assert ids[7].startswith(b'clasale8') and 3 not in ids and len(ids) == 26


@pytest.mark.parametrize('bad', [
    {'name': 'NEW TEAM\n'}, {'abbr': 'NTM\n'}, {'stadium': 'grass\n'},
    {'name': 'NEW\nTEAM'}, {'abbr': 'N\nM'}, {'stadium': 'gr\nss'}])
def test_newline_in_text_fields_is_bad_form(league, bad):
    before = snap(league)
    assert ct.create_team(league, form(**bad), 5)['status'] == 'bad-form'
    assert snap(league) == before
