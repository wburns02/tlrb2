#!/usr/bin/env python3
"""C72c: the CREATE A PLAYER NEW TEAM screen (S_NT, tools/m4/create.py). Run:
  python3 -m pytest -q tools/m4/test_create_newteam.py
The league is test_create_team's synthetic league (7 teams with full rosters; MAJ and V20 files in
tmp_path). Every refusal compares the whole league directory byte for byte before and after. The
render tests record the draw_text calls instead of drawing glyphs, so they need no stock fonts and
never skip."""
import copy
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import pytest  # noqa: E402

import create as cr  # noqa: E402
import create_team as ct  # noqa: E402
import dynview  # noqa: E402
import teamids  # noqa: E402
import v20  # noqa: E402
from test_create_team import make_league, snap, HDR, REC  # noqa: E402

ENTER, ESC, BACK = dynview.KEY_ENTER, dynview.KEY_ESC, cr.KEY_BACK
UP, DOWN = dynview.KEY_UP, dynview.KEY_DOWN
LEFT, RIGHT = dynview.KEY_LEFT, dynview.KEY_RIGHT
N_KEY, LOWER_N = 78, 110
SPACE, DOT = 32, 46
# the session seed after one LCG step from start_state's seed 1 (requirement 7d)
LCG_1 = (1 * 1103515245 + 12345) % 2 ** 31
# team name -> stem in test_create_team's league
STEM_OF = {'ALPHA': 'clasale1', 'BRAVO': 'clasale2', 'CHARLIE': 'clasale3', 'DELTA': 'clasalw1',
           'ECHO': 'clasnle1', 'FOXTROT': 'clasnle2', 'GOLF': 'clasnlw1'}
# from any row: down to CREATE (row 5), then press it
CREATE_KEYS = [DOWN] * 6 + [ENTER]


@pytest.fixture
def league(tmp_path):
    return make_league(str(tmp_path / 'lg'))


def typed(text):
    return [ord(c) for c in text]


def walk(ctx, keys, st=None):
    st = cr.start_state() if st is None else st
    ex = False
    for k in keys:
        st, ex = cr.step(st, k, ctx)
    return st, ex


def nt_ctx(lg, teams=None):
    """The ctx CREATE uses. anms_dir None: create_team takes the default faces. fonts (None, None):
    render runs with draw_text stubbed."""
    return {'league_dir': lg, 'anms_dir': None,
            'teams': cr.teams(lg) if teams is None else teams, 'fonts': (None, None)}


def team_index(ctx, name):
    return next(i for i, t in enumerate(ctx['teams']) if t[2] == name)


def open_nt(ctx, name='BRAVO'):
    """The state on NEW TEAM for the team called name: DOWN to its row, then N."""
    st, _ = walk(ctx, [DOWN] * team_index(ctx, name) + [N_KEY])
    return st


def form_state(ctx, team, name, abbr):
    """NEW TEAM for team with NAME and ABBR typed; the cursor is left on row 1 (ABBR)."""
    st, _ = walk(ctx, typed(name) + [DOWN] + typed(abbr), open_nt(ctx, team))
    return st


def set_stadium(lg, stem, raw8):
    """Write the 8 stadium bytes (header 19..26) of a team's V20."""
    with open(os.path.join(lg, stem.upper() + '.V20'), 'r+b') as fh:
        fh.seek(19)
        fh.write(raw8.ljust(8, b'\0'))


def set_maj_day(lg, day):
    with open(os.path.join(lg, 'LEAGUE.MAJ'), 'r+b') as fh:
        fh.seek(ct.DAY_OFF)
        fh.write(bytes([day]))


def plant_stems(lg):
    """Every free stem of AL division 0 (clasale4..9) gets a V20 file: no-stem."""
    for n in range(4, 10):
        open(os.path.join(lg, 'CLASALE%d.V20' % n), 'wb').close()


def fill_pools(lg):
    """POOL1..4 exist, are full (every record named) and are the right size: pool."""
    img = bytearray(cr.IMAGE_LEN)
    for r in range(80):
        img[HDR + REC * r] = 1
    for n in range(1, 5):
        with open(os.path.join(lg, 'POOL%d.V20' % n), 'wb') as fh:
            fh.write(bytes(img))


def fill_ids(lg):
    """TEAMID.DAT with every AL id 0..15 taken by junk stems (the stems still free): no-id."""
    with open(os.path.join(lg, 'LEAGUE.MAJ'), 'rb') as fh:
        table = bytearray(teamids.make_table(fh.read()))
    for k in range(16):
        if table[8 * k] == 0:
            table[8 * k:8 * k + 8] = b'JUNK%04d' % k
    with open(os.path.join(lg, 'TEAMID.DAT'), 'wb') as fh:
        fh.write(bytes(table))


def draw_log(monkeypatch):
    """Records (text, colour) of every draw_text call, with text_width stubbed."""
    seen = []
    monkeypatch.setattr(cr, 'draw_text', lambda fb, font, x, y, s, color: seen.append((s, color)))
    monkeypatch.setattr(cr, 'text_width', lambda font, s: 6 * len(s))
    return seen


# ---------------------------------------------------------------- entry and exit
def test_footer_and_screen_constants():
    assert cr.S_NT == 9 and cr.S_TRADE_OFFER == 8
    assert cr.FOOT_TEAM == 'UP DOWN  ENTER PICK  N NEW TEAM  ESC EXIT'
    assert cr.FOOT_NT == 'UP DOWN LEFT RIGHT  ENTER  ESC TEAMS'


def test_n_opens_the_form_for_the_highlighted_team(league):
    ctx = nt_ctx(league)
    row = team_index(ctx, 'BRAVO')
    st, ex = walk(ctx, [DOWN] * row + [N_KEY])
    # POSITIVE CONTROL: without the N entry in _step_team, this first assertion fails
    # (the state stays on S_TEAM), so the screen is never S_NT.
    assert st['screen'] == cr.S_NT
    assert (st['team'], st['cursor'], ex) == (row, 0, False)
    assert st['nt'] == {'name': '', 'abbr': '', 'main': 1, 'accent': 8, 'stad': 0,
                        'stads': ['grass']}


@pytest.mark.parametrize('key', [N_KEY, LOWER_N])
def test_n_and_lower_case_n_both_open_the_form(league, key):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [key])
    assert (st['screen'], st['team'], st['cursor']) == (cr.S_NT, 0, 0)


def test_n_with_no_teams_does_nothing(league):
    ctx = nt_ctx(league, teams=[])
    st, ex = walk(ctx, [N_KEY, LOWER_N])
    assert (st['screen'], st['cursor'], st['team'], ex) == (cr.S_TEAM, 0, 0, False)
    assert st['screen'] != cr.S_NT


def test_esc_returns_to_the_team_list_on_that_team(league):
    ctx = nt_ctx(league)
    row = team_index(ctx, 'CHARLIE')
    st, ex = walk(ctx, [DOWN] * row + [N_KEY, ESC])
    assert (st['screen'], st['cursor'], st['team'], ex) == (cr.S_TEAM, row, row, False)


# ---------------------------------------------------------------- rows and keys
def test_up_and_down_move_one_row_without_wrap(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [UP], open_nt(ctx))
    assert st['cursor'] == 0
    st, _ = walk(ctx, [DOWN] * 5, st)
    assert st['cursor'] == 5
    st, _ = walk(ctx, [DOWN], st)
    assert st['cursor'] == 5
    st, _ = walk(ctx, [UP], st)
    assert st['cursor'] == 4


def test_enter_moves_down_and_creates_on_the_last_row(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [ENTER] * 5, open_nt(ctx))
    assert (st['cursor'], st['msg'], st['screen']) == (5, 0, cr.S_NT)
    st, _ = walk(ctx, [ENTER], st)
    assert (st['cursor'], st['msg'], st['screen']) == (5, 'TYPE A TEAM NAME', cr.S_NT)


def test_name_typing_rules(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [SPACE], open_nt(ctx))
    assert st['nt']['name'] == ''                      # no leading space
    st, _ = walk(ctx, typed('new team'), st)
    assert st['nt']['name'] == 'NEW TEAM'              # lower case folds to upper case
    st, _ = walk(ctx, [DOT, ord('7'), ord('!'), LEFT, RIGHT], st)
    assert st['nt']['name'] == 'NEW TEAM.'             # '.' appends; digit, '!' and arrows do not
    st, _ = walk(ctx, [SPACE], st)
    assert st['nt']['name'] == 'NEW TEAM. '
    st, _ = walk(ctx, typed('abcdefg'), st)
    assert st['nt']['name'] == 'NEW TEAM. ABC'         # 13 chars at most
    st, _ = walk(ctx, [SPACE, DOT], st)
    assert st['nt']['name'] == 'NEW TEAM. ABC'
    st, _ = walk(ctx, [BACK] * 3, st)
    assert st['nt']['name'] == 'NEW TEAM. '
    st, _ = walk(ctx, typed('x'), st)
    assert st['nt']['name'] == 'NEW TEAM. X'
    st, _ = walk(ctx, [BACK] * 20, open_nt(ctx))
    assert st['nt']['name'] == ''                      # BACKSPACE on an empty field stays empty


def test_abbr_typing_rules(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [DOWN], open_nt(ctx))
    st, _ = walk(ctx, typed('ab'), st)
    assert st['nt']['abbr'] == 'AB'
    st, _ = walk(ctx, typed('cd'), st)
    assert st['nt']['abbr'] == 'ABC'                   # 3 chars at most
    st, _ = walk(ctx, [SPACE, DOT, ord('7')], st)
    assert st['nt']['abbr'] == 'ABC'                   # no space, no '.', no digit
    st, _ = walk(ctx, [BACK], st)
    assert st['nt']['abbr'] == 'AB'
    st, _ = walk(ctx, [BACK] * 3, st)
    assert st['nt']['abbr'] == ''
    assert st['nt']['name'] == ''                      # typing on row 1 never reaches NAME


def test_colour_rows_cycle_and_wrap_both_ways(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [DOWN, DOWN], open_nt(ctx))     # row 2, MAIN COLOR (NAVY, index 1)
    assert st['cursor'] == 2 and st['nt']['main'] == 1
    mains = []
    for k in (LEFT, LEFT, RIGHT, RIGHT, RIGHT):
        st, _ = walk(ctx, [k], st)
        mains.append(st['nt']['main'])
    assert mains == [0, 15, 0, 1, 2]                   # wraps below 0 and above 15
    st, _ = walk(ctx, [DOWN], st)                      # row 3, ACCENT COLOR (RED, index 8)
    assert st['cursor'] == 3 and st['nt']['accent'] == 8
    st, _ = walk(ctx, [RIGHT] * 8, st)
    assert st['nt']['accent'] == 0                     # 8 + 8 wraps to 0
    st, _ = walk(ctx, [LEFT], st)
    assert st['nt']['accent'] == 15


@pytest.mark.parametrize('row', [2, 3, 4, 5])
def test_typing_only_reaches_name_and_abbr(league, row):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [DOWN] * row, open_nt(ctx))
    before = copy.deepcopy(st['nt'])
    st, _ = walk(ctx, typed('xyz') + [SPACE, DOT, BACK], st)
    assert st['nt'] == before and st['cursor'] == row


@pytest.mark.parametrize('row', [0, 1, 5])
def test_left_and_right_do_nothing_on_name_abbr_and_create(league, row):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [DOWN] * row, open_nt(ctx))
    before = copy.deepcopy(st['nt'])
    st, _ = walk(ctx, [LEFT, RIGHT], st)
    assert st['nt'] == before and (st['cursor'], st['screen']) == (row, cr.S_NT)


def test_stadium_default_is_the_replaced_teams_own_stadium_and_cycles(league):
    set_stadium(league, STEM_OF['ALPHA'], b'ASTRO')
    set_stadium(league, STEM_OF['BRAVO'], b'grass')
    set_stadium(league, STEM_OF['CHARLIE'], b'ASTRO\0XY')   # cut at the NUL: a repeat of ASTRO
    set_stadium(league, STEM_OF['DELTA'], b'Big1')          # kept in its stored case
    set_stadium(league, STEM_OF['ECHO'], b'')               # empty: not listed
    set_stadium(league, STEM_OF['FOXTROT'], b'bad-stad')    # '-' is not A-Za-z0-9: not listed
    set_stadium(league, STEM_OF['GOLF'], b'ABCDEFGH')       # 8 chars: listed
    ctx = nt_ctx(league)
    assert [d for _k, _s, d in ctx['teams']] == ['ALPHA', 'BRAVO', 'CHARLIE', 'DELTA', 'ECHO',
                                                 'FOXTROT', 'GOLF']
    st = open_nt(ctx, 'DELTA')
    assert st['nt']['stads'] == ['ASTRO', 'grass', 'Big1', 'ABCDEFGH']
    assert st['nt']['stad'] == 2                       # DELTA's own stadium
    assert open_nt(ctx, 'BRAVO')['nt']['stad'] == 1
    assert open_nt(ctx, 'ECHO')['nt']['stad'] == 0     # its own stadium is empty: index 0
    st, _ = walk(ctx, [DOWN] * 4, st)                  # row 4, STADIUM
    seq = []
    for k in (LEFT, LEFT, LEFT, RIGHT, RIGHT):
        st, _ = walk(ctx, [k], st)
        seq.append(st['nt']['stad'])
    assert seq == [1, 0, 3, 0, 1]                      # wraps both ways


def test_stadium_list_is_grass_when_no_team_has_one(league):
    for stem in STEM_OF.values():
        set_stadium(league, stem, b'')
    ctx = nt_ctx(league)
    st = open_nt(ctx, 'BRAVO')
    assert st['nt']['stads'] == ['grass'] and st['nt']['stad'] == 0
    st, _ = walk(ctx, [DOWN] * 4 + [LEFT], st)
    assert st['nt']['stad'] == 0
    st, _ = walk(ctx, [RIGHT], st)
    assert st['nt']['stad'] == 0


def test_step_never_mutates_the_state_it_was_given(league):
    ctx = nt_ctx(league)
    st0, _ = walk(ctx, typed('ab') + [DOWN, DOWN], open_nt(ctx))   # row 2, name 'AB'
    snapshot = copy.deepcopy(st0)
    for k in (ord('x'), SPACE, BACK, LEFT, RIGHT, UP, DOWN, ENTER, ESC):
        cr.step(st0, k, ctx)
        assert st0 == snapshot
    out, _ = cr.step(st0, LEFT, ctx)
    assert out['nt']['main'] == 0 and st0['nt']['main'] == 1
    assert out['nt'] is not st0['nt'] and out['nt']['stads'] is not st0['nt']['stads']
    # CREATE refused on the empty name: the input state is still untouched
    st5, _ = walk(ctx, [DOWN] * 5, open_nt(ctx))
    snapshot5 = copy.deepcopy(st5)
    out5, _ = cr.step(st5, ENTER, ctx)
    assert st5 == snapshot5 and out5['msg'] == 'TYPE A TEAM NAME'


def test_the_message_is_cleared_by_the_next_key(league):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, CREATE_KEYS, open_nt(ctx))
    assert st['msg'] == 'TYPE A TEAM NAME'
    st, _ = walk(ctx, [UP], st)
    assert st['msg'] == 0


def test_palette_and_ramp():
    assert [n for n, _rgb in cr.PALETTE] == ['BLACK', 'NAVY', 'ROYAL', 'SKY', 'GREEN', 'TEAL',
                                            'PURPLE', 'MAROON', 'RED', 'ORANGE', 'GOLD',
                                            'YELLOW', 'BROWN', 'GRAY', 'SILVER', 'WHITE']
    assert cr.PALETTE[1] == ('NAVY', (6, 9, 26)) and cr.PALETTE[8] == ('RED', (50, 8, 10))
    for i, (_name, rgb) in enumerate(cr.PALETTE):
        assert all(0 <= v <= 63 for v in rgb)
        shades = cr.ramp(i)
        assert len(shades) == 8 and shades[4] == rgb   # shade 4 is the colour itself
        assert all(0 <= v <= 63 for shade in shades for v in shade)
        for k in range(7):                             # light to dark
            assert all(shades[k + 1][c] <= shades[k][c] for c in range(3))
    assert cr.ramp(8) == [(63, 16, 20), (63, 14, 17), (63, 12, 15), (62, 10, 12),
                          (50, 8, 10), (37, 6, 7), (25, 4, 5), (12, 2, 2)]


# ---------------------------------------------------------------- CREATE: refusals
@pytest.mark.parametrize('name, abbr', [('NEW TEAM', ''), ('', 'NTM'), ('', '')])
def test_create_with_an_empty_name_or_a_short_abbr_writes_nothing(league, name, abbr):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', name, abbr)
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    want = 'TYPE A TEAM NAME' if name == '' else 'ABBR NEEDS 2 OR 3 LETTERS'
    assert st['msg'] == want and (st['screen'], st['cursor']) == (cr.S_NT, 5)
    assert (st['nt']['name'], st['nt']['abbr']) == (name, abbr)
    assert snap(league) == before


@pytest.mark.parametrize('name, abbr', [
    ('BRAVO', 'NTM'),        # the replaced team's own name counts
    ('ALPHA', 'NTM'),        # another team's name
    ('NEW TEAM', 'ALP'),     # another team's abbr
    ('NEW TEAM', 'BRA'),     # the replaced team's own abbr
])
def test_duplicate_name_or_abbr_is_refused(league, name, abbr):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', name, abbr)
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'NAME OR ABBR ALREADY USED'
    assert (st['screen'], st['cursor']) == (cr.S_NT, 5)
    assert (st['nt']['name'], st['nt']['abbr']) == (name, abbr)
    assert snap(league) == before


def test_season_under_way_is_refused(league):
    set_maj_day(league, 5)
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'SEASON UNDER WAY' and st['screen'] == cr.S_NT
    assert st['nt']['name'] == 'NEW TEAM' and snap(league) == before


def test_no_stem_is_refused_as_league_full(league):
    plant_stems(league)
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'LEAGUE FULL' and st['screen'] == cr.S_NT
    assert st['nt']['abbr'] == 'NTM' and snap(league) == before


def test_no_id_is_refused_as_league_full(league):
    fill_ids(league)
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'LEAGUE FULL' and st['screen'] == cr.S_NT
    assert snap(league) == before


def test_all_pools_full_is_refused_as_pool_full(league):
    fill_pools(league)
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'POOL FULL' and st['screen'] == cr.S_NT
    assert st['nt']['name'] == 'NEW TEAM' and snap(league) == before


def test_a_team_whose_v20_is_gone_is_refused_as_team_not_found(league):
    ctx = nt_ctx(league)                               # BRAVO is listed while its file exists
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    os.remove(os.path.join(league, 'CLASALE2.V20'))
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'TEAM NOT FOUND' and st['screen'] == cr.S_NT
    assert snap(league) == before


def test_a_team_missing_from_the_maj_is_refused_as_team_not_found(league):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    ctx['teams'] = [(k, 'nope', d) for k, _s, d in ctx['teams']]   # no MAJ entry has this stem
    before = snap(league)
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == 'TEAM NOT FOUND' and snap(league) == before


@pytest.mark.parametrize('code, msg', [
    ('bad-form', 'NAME OR ABBR ALREADY USED'),
    ('season-under-way', 'SEASON UNDER WAY'),
    ('no-stem', 'LEAGUE FULL'),
    ('no-id', 'LEAGUE FULL'),
    ('pool', 'POOL FULL'),
    ('no-team', 'TEAM NOT FOUND'),
    ('no-league', 'NO LEAGUE FILE'),
])
def test_every_create_status_shows_its_message_and_keeps_the_form(league, monkeypatch, code,
                                                                  msg):
    ctx = nt_ctx(league)
    monkeypatch.setattr(ct, 'create_team', lambda *args, **kw: {'status': code})
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert st['msg'] == msg and st['screen'] == cr.S_NT
    assert (st['nt']['name'], st['nt']['abbr'], st['cursor']) == ('NEW TEAM', 'NTM', 5)
    assert st['seed'] == LCG_1                         # the seed steps on every CREATE


# ---------------------------------------------------------------- CREATE: the good form
def test_create_calls_create_team_with_the_requirement_7d_form(league, monkeypatch):
    ctx = nt_ctx(league)
    calls = []
    real = ct.create_team

    def spy(d, form, seed, anms=None):
        calls.append((d, copy.deepcopy(form), seed, anms))
        return real(d, form, seed, anms)

    monkeypatch.setattr(ct, 'create_team', spy)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert calls == [(league, {'replace': (0, 1), 'name': 'NEW TEAM', 'abbr': 'NTM',
                               'stadium': 'grass', 'main': cr.ramp(1), 'accent': cr.ramp(8)},
                      LCG_1, None)]


def test_create_writes_the_new_team_and_lands_on_its_slots(league):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert (st['screen'], st['msg'], st['cursor']) == (cr.S_SLOT, 'TEAM CREATED', 0)
    assert st['seed'] == LCG_1
    stems = [s for _k, s, _d in ctx['teams']]
    assert 'clasale4' in stems and 'clasale2' not in stems   # the new stem; the old one is gone
    assert ctx['teams'][st['team']][1] == 'clasale4'
    assert st['image'] == cr.read_v20(league, 'clasale4')
    # the V20 header: name, abbr, stadium and both colour ramps at their offsets
    with open(os.path.join(league, 'CLASALE4.V20'), 'rb') as fh:
        team = v20.Team(fh.read())
    assert (team.name, team.abbr, team.stadium) == ('NEW TEAM', 'NTM', 'grass')
    main, accent = team.colors()
    assert [tuple(c) for c in main] == cr.ramp(1)
    assert [tuple(c) for c in accent] == cr.ramp(8)
    # the MAJ: the replaced slot now holds the new name, abbr and stem
    with open(os.path.join(league, 'LEAGUE.MAJ'), 'rb') as fh:
        maj = fh.read()
    assert (0, 1, b'clasale4') in teamids.maj_teams(maj)
    n0 = teamids.S[0] + teamids.O_NAMES + 16
    assert maj[n0:n0 + 16].split(b'\0', 1)[0] == b'NEW TEAM'
    # the new team has 40 named players and its slot list is shown
    assert sum(1 for s in range(40) if cr.record(st['image'], s)[0]) == 40
    title, _cols, rows, _foot, hl = cr._list_view(st, ctx)
    assert title == 'PICK A SLOT: NEW TEAM' and len(rows) == 40 and hl is True


def test_same_keys_on_two_copies_give_identical_files(tmp_path):
    results = []
    for name in ('a', 'b'):
        lg = make_league(str(tmp_path / name))
        ctx = nt_ctx(lg)
        keys = [DOWN] * team_index(ctx, 'BRAVO') + [N_KEY] + typed('new team') + [DOWN] \
            + typed('ntm') + CREATE_KEYS
        st, _ = walk(ctx, keys)
        results.append((snap(lg), st['seed'], st['msg']))
    assert results[0] == results[1]
    assert results[0][1] == LCG_1 and results[0][2] == 'TEAM CREATED'


def test_the_status_fallback_when_the_new_team_is_not_listed(league, monkeypatch):
    ctx = nt_ctx(league)
    monkeypatch.setattr(cr, 'teams', lambda lg: [])
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NTM')
    st, _ = walk(ctx, CREATE_KEYS, st)
    assert (st['screen'], st['msg']) == (cr.S_TEAM, 'TEAM CREATED')


# ---------------------------------------------------------------- render
@pytest.mark.parametrize('row', range(6))
def test_render_rows_footer_and_highlight_for_each_cursor_row(league, monkeypatch, row):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NT')
    st, _ = walk(ctx, [UP] * 6 + [DOWN] * row, st)
    seen = draw_log(monkeypatch)
    fb = cr.render(st, ctx)
    assert len(fb) == dynview.FB_SIZE == 64000
    assert ('NEW TEAM: BRAVO', cr.C_WHITE) in seen and (cr.FOOT_NT, cr.C_WHITE) in seen
    cells = [('NAME', 'NEW TEAM' + ('^' if row == 0 else '')),
             ('ABBR', 'NT' + ('^' if row == 1 else '')),
             ('MAIN COLOR', 'NAVY'), ('ACCENT COLOR', 'RED'),
             ('STADIUM', 'GRASS'), ('CREATE', 'PRESS ENTER')]
    for i, (label, value) in enumerate(cells):
        colour = cr.C_WHITE if i == row else cr.C_BLACK
        assert (label, colour) in seen and (value, colour) in seen


def test_list_view_rows_follow_requirement_8(league):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'NEW TEAM', 'NT')
    st, _ = walk(ctx, [DOWN], st)                       # row 2: no caret on the name
    title, cols, rows, footer, hl = cr._list_view(st, ctx)
    assert title == 'NEW TEAM: BRAVO' and hl is True and footer == cr.FOOT_NT
    assert cols == [('FIELD', dynview._cx(0), 13, 'L'), ('VALUE', dynview._cx(14), 27, 'L')]
    assert rows == [('NAME', 'NEW TEAM'), ('ABBR', 'NT'), ('MAIN COLOR', 'NAVY'),
                    ('ACCENT COLOR', 'RED'), ('STADIUM', 'GRASS'), ('CREATE', 'PRESS ENTER')]


def test_the_caret_leaves_a_full_name_and_a_full_abbr(league):
    ctx = nt_ctx(league)
    st = form_state(ctx, 'BRAVO', 'ABCDEFGHIJKLMNOP', 'ABCD')
    assert st['nt']['name'] == 'ABCDEFGHIJKLM' and st['nt']['abbr'] == 'ABC'
    st, _ = walk(ctx, [UP], st)                         # row 0
    assert cr._list_view(st, ctx)[2][0] == ('NAME', 'ABCDEFGHIJKLM')
    st, _ = walk(ctx, [DOWN], st)                       # row 1
    assert cr._list_view(st, ctx)[2][1] == ('ABBR', 'ABC')


def test_render_shows_the_message_in_place_of_the_footer(league, monkeypatch):
    ctx = nt_ctx(league)
    st, _ = walk(ctx, [DOWN] + typed('NTM') + CREATE_KEYS, open_nt(ctx))   # no name
    assert st['msg'] == 'TYPE A TEAM NAME'
    seen = draw_log(monkeypatch)
    fb = cr.render(st, ctx)
    assert len(fb) == 64000
    assert ('TYPE A TEAM NAME', cr.C_WHITE) in seen
    assert not any(s == cr.FOOT_NT for s, _c in seen)
