#!/usr/bin/env python3
"""C72c lane T: the C NEW TEAM screen (tools/m4/create_c/create.c, S_NT) equals the Python reference
(tools/m4/create.py S_NT and create_team.py). Run:
  python3 -m pytest -q tools/m4/test_create_newteam_c.py

BASE COMMIT: 060d4e7, where create.c has no S_NT and no /CTEAM: switch. Every test that starts the
C host fails there (the old binary does not know /CTEAM:, so run_c's argv is refused, and N does
nothing in C). The state tests never start the C host and check only the Python reference, so they
pass there. The file therefore does not fail as a whole on the base commit: the C-running tests do.

Frame parity: create_host /KEYS /RAW (with /CTEAM: create_team_host) writes the 64000 B frame,
which must equal cr.render of the Python state after the same keys, byte for byte. League parity:
two byte-equal copies of one league, Python create_team in process and the C create_team_host
through /CTEAM:. Every file of the two league dirs must be byte equal, and CTEAM.OUT must never be
left behind.

Fonts: the frame tests need MAIN.FNT and BOLD.FNT in m4.test_create.FILES and skip through
need_fonts when they are missing. The state tests and the hand-computed palette ramp run without
fonts.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import pytest  # noqa: E402

import create as cr  # noqa: E402
import dynview  # noqa: E402
import v20  # noqa: E402
import test_create_c as tcc  # noqa: E402  (importing it builds create_host)
import test_create_newteam as tcn  # noqa: E402
import test_create_team as tct  # noqa: E402
from m4.test_create import make_league, make_anms, need_fonts, FILES  # noqa: E402

ENTER, ESC = dynview.KEY_ENTER, dynview.KEY_ESC
UP, DOWN = dynview.KEY_UP, dynview.KEY_DOWN
LEFT, RIGHT = dynview.KEY_LEFT, dynview.KEY_RIGHT
BACK = cr.KEY_BACK
N_KEY, N_LOWER = 78, 110
SPACE, DOT = 32, 46
FB_SIZE = 64000

# Hand-computed from the contract min(63, v * (16 - 2 * k) // 8), k = 0..7, per channel v:
# BLACK (12, 12, 12): k=0 12*16//8 = 24, k=1 12*14//8 = 21, k=2 18, k=3 15, k=4 12, k=5 9,
#   k=6 6, k=7 3.
# NAVY (6, 9, 26): k=1 6*14//8 = 10, 9*14//8 = 15, 26*14//8 = 45; k=7 6*2//8 = 1, 9*2//8 = 2,
#   26*2//8 = 6.
# WHITE (60, 60, 60): k=0..3 60*16//8 = 120, 105, 90, 75, clamped to 63; k=4 60; k=5 45; k=6 30;
#   k=7 15.
BLACK_RAMP = [(24, 24, 24), (21, 21, 21), (18, 18, 18), (15, 15, 15),
              (12, 12, 12), (9, 9, 9), (6, 6, 6), (3, 3, 3)]
NAVY_RAMP = [(12, 18, 52), (10, 15, 45), (9, 13, 39), (7, 11, 32),
             (6, 9, 26), (4, 6, 19), (3, 4, 13), (1, 2, 6)]
WHITE_RAMP = [(63, 63, 63), (63, 63, 63), (63, 63, 63), (63, 63, 63),
              (60, 60, 60), (45, 45, 45), (30, 30, 30), (15, 15, 15)]

# (id, typed name, typed abbr, edit of the league before the run or None, Python state footer)
REFUSALS = [
    ('empty-name', '', 'NTM', None, 'TYPE A TEAM NAME'),
    ('space-only-name', ' ', 'NTM', None, 'TYPE A TEAM NAME'),
    ('one-letter-abbr', 'NEW TEAM', 'N', None, 'ABBR NEEDS 2 OR 3 LETTERS'),
    ('duplicate-name', 'ALPHA', 'NTM', None, 'NAME OR ABBR ALREADY USED'),
    ('duplicate-abbr', 'NEW TEAM', 'ALP', None, 'NAME OR ABBR ALREADY USED'),
    ('season-under-way', 'NEW TEAM', 'NTM', lambda d: tcn.set_maj_day(d, 5), 'SEASON UNDER WAY'),
    ('no-stem', 'NEW TEAM', 'NTM', tcn.plant_stems, 'LEAGUE FULL'),
    ('pool-full', 'NEW TEAM', 'NTM', tcn.fill_pools, 'POOL FULL'),
    ('no-id', 'NEW TEAM', 'NTM', tcn.fill_ids, 'LEAGUE FULL'),
]

# (id, keys, league kind): UI key sequences, each compared frame by frame with the Python render.
UI_CASES = [
    ('n-opens-first-team', [N_KEY], 'stadium'),
    ('lower-n-opens-second-team', [DOWN, N_LOWER], 'stadium'),
    ('n-then-esc-back-to-list', [DOWN, DOWN, N_KEY, ESC], 'stadium'),
    ('name-13-limit', [N_KEY] + [ord(c) for c in 'abcdefghijklmnopqrstuvwxyz'], 'stadium'),
    ('name-leading-space-skip-and-dot', [N_KEY, SPACE, SPACE, DOT, SPACE, ord('a'), ord('b')],
     'stadium'),
    ('name-backspace', [N_KEY] + [ord(c) for c in 'new'] + [BACK, ord('x')] + [BACK] * 4,
     'stadium'),
    ('abbr-3-limit-and-backspace', [N_KEY, DOWN] + [ord(c) for c in 'abcd'] + [BACK]
     + [ord(c) for c in 'z9.'], 'stadium'),
    ('main-colour-wraps-both-ways', [N_KEY, DOWN, DOWN, LEFT, LEFT, RIGHT, RIGHT, RIGHT],
     'stadium'),
    ('accent-colour-wraps-both-ways', [N_KEY, DOWN, DOWN, DOWN] + [RIGHT] * 9 + [LEFT] * 2,
     'stadium'),
    ('stadium-wraps-both-ways', [N_KEY] + [DOWN] * 4 + [LEFT, LEFT, RIGHT, RIGHT, RIGHT],
     'stadium'),
    ('up-and-down-stop-at-both-ends', [N_KEY, UP, UP] + [DOWN] * 8 + [UP, UP], 'stadium'),
    ('enter-moves-down-to-create-row', [N_KEY] + [ENTER] * 5, 'stadium'),
    ('typed-form-with-colours', [DOWN, N_KEY] + [ord(c) for c in 'new team'] + [DOWN]
     + [ord(c) for c in 'nt'] + [DOWN, RIGHT, RIGHT, DOWN, LEFT], 'stadium'),
    ('n-with-no-teams', [N_KEY, N_LOWER], 'none'),
]


def typed(text):
    return [ord(c) for c in text]


def create_keys(name, abbr):
    """From the team list of ct_league: DOWN to BRAVO (the second team), N, NAME, ABBR, down to the
    CREATE row, ENTER."""
    return [DOWN, N_KEY] + typed(name) + [DOWN] + typed(abbr) + [DOWN] * 4 + [ENTER]


def stadium_league(d):
    """test_create.make_league (BOSTON, DETROIT, YANKEES, CUBS, SLN; team list order BOS, DET, NYA,
    CHI, SLN) with three stadiums: BOS ASTRO, DET grass, NYA Big1 (CHI and SLN have none)."""
    base = make_league(d)
    tcn.set_stadium(base, 'BOS', b'ASTRO')
    tcn.set_stadium(base, 'DET', b'grass')
    tcn.set_stadium(base, 'NYA', b'Big1')
    return base


def ct_league(d):
    """test_create_team's 7 team league (ALPHA, BRAVO, ... GOLF, full rosters). The list order is
    ALPHA, BRAVO, CHARLIE, DELTA, ECHO, FOXTROT, GOLF. Every stadium is 'grass' unless a test
    sets one."""
    return tct.make_league(d)


def state_ctx(d):
    """The ctx of a step-only run: no fonts, so render is never called."""
    return {'league_dir': d, 'anms_dir': None, 'teams': cr.teams(d), 'fonts': None}


def walk(ctx, keys, st=None):
    st = cr.start_state() if st is None else st
    ex = False
    for k in keys:
        st, ex = cr.step(st, k, ctx)
    return st, ex


def run_py(league, keys, anms, fonts=FILES):
    """The Python side: start_state, step on every key, render. Returns (state, frame, ctx)."""
    ctx = cr.load_ctx(league, fonts, anms)
    st = cr.start_state()
    for k in keys:
        st, _ex = cr.step(st, k, ctx)
    return st, bytes(cr.render(st, ctx)), ctx


def run_c(work, league, keys, anms, cteam=None, fonts=FILES):
    """The C side: create_host /KEYS /RAW on league. cteam is the /CTEAM: program (default the built
    create_team_host). Returns the 64000 B frame."""
    fd, raw = tempfile.mkstemp(dir=work, suffix='.raw')
    os.close(fd)
    argv = [tcc.HOST, '/CTEAM:' + (cteam or tcc.cteam_host())]
    if keys:
        argv.append('/KEYS:' + tcc.toks(keys))
    argv += ['/RAW:' + raw, league, fonts, anms]
    r = subprocess.run(argv, capture_output=True, text=True, timeout=300, cwd=work)
    assert r.returncode == 0, 'create_host rc %d: %s' % (r.returncode, r.stderr[:400])
    with open(raw, 'rb') as fh:
        return fh.read()


def run_pair(tmp_path, keys, base, cteam=None):
    """Both sides on two byte-equal copies of base: Python (step, render, create_team in process)
    and C (create_host, /CTEAM: create_team_host). Returns the state, both frames and both league
    dirs."""
    work = tempfile.mkdtemp(dir=str(tmp_path))
    pl = os.path.join(work, 'py_league')
    cl = os.path.join(work, 'c_league')
    shutil.copytree(base, pl)
    shutil.copytree(base, cl)
    anms = make_anms(os.path.join(work, 'anms'))
    st, fb_py, _ctx = run_py(pl, keys, anms)
    fb_c = run_c(work, cl, keys, anms, cteam)
    return types.SimpleNamespace(st=st, fb_py=fb_py, fb_c=fb_c, pl=pl, cl=cl, base=base)


def assert_same_frame(fb_c, fb_py, what):
    """The C frame equals the Python frame. On a mismatch the message gives the number of differing
    bytes and the first one (x, y) with both values."""
    assert len(fb_py) == FB_SIZE and len(fb_c) == FB_SIZE, what
    if fb_c != fb_py:
        bad = [i for i in range(FB_SIZE) if fb_c[i] != fb_py[i]]
        i = bad[0]
        raise AssertionError('%s: %d of %d bytes differ, first at %d (x %d y %d): c %d py %d'
                             % (what, len(bad), FB_SIZE, i, i % 320, i // 320, fb_c[i], fb_py[i]))


def assert_no_out_file(league):
    assert not os.path.exists(os.path.join(league, 'CTEAM.OUT'))


def v20_colours(path):
    """(main ramp, accent ramp) of a team V20 as lists of (r, g, b) tuples."""
    with open(path, 'rb') as fh:
        main, accent = v20.Team(fh.read()).colors()
    return [tuple(c) for c in main], [tuple(c) for c in accent]


# ---------------------------------------------------------------- positive control
@need_fonts
def test_positive_control_n_key_removed(tmp_path):
    """POSITIVE CONTROL: the first parity test that opens the NEW TEAM form (N on the team list, the
    first team highlighted). It fails when the N key handling is removed:
    - removed from create.py (the N branch of _step_team): the first assertion fails,
      `assert r.st['screen'] == cr.S_NT`, because the screen stays S_TEAM;
    - removed from create.c (the `(key == 78 || key == 110) && g_nteams` branch of step_team): the
      Python side still opens the form and the exact assertion that fails is
      `assert_same_frame(r.fb_c, r.fb_py, 'N opens NEW TEAM')`, which raises
      AssertionError 'N opens NEW TEAM: <n> of 64000 bytes differ, first at ...' (the C frame still
      shows the team list)."""
    base = stadium_league(str(tmp_path / 'base'))
    r = run_pair(tmp_path, [N_KEY], base)
    assert r.st['screen'] == cr.S_NT
    assert_same_frame(r.fb_c, r.fb_py, 'N opens NEW TEAM')


# ---------------------------------------------------------------- N key
@pytest.mark.parametrize('key', [N_KEY, N_LOWER], ids=['N', 'n'])
def test_n_key_opens_form_state(tmp_path, key):
    d = stadium_league(str(tmp_path / 'lg'))
    st, ex = walk(state_ctx(d), [DOWN, key])
    assert (st['screen'], st['team'], st['cursor'], ex) == (cr.S_NT, 1, 0, False)
    assert st['nt'] == {'name': '', 'abbr': '', 'main': 1, 'accent': 8, 'stad': 1,
                        'stads': ['ASTRO', 'grass', 'Big1']}       # DETROIT's own stadium


def test_n_key_esc_returns_to_the_team_list_state(tmp_path):
    d = stadium_league(str(tmp_path / 'lg'))
    st, ex = walk(state_ctx(d), [DOWN, DOWN, N_KEY, ESC])
    assert (st['screen'], st['cursor'], st['team'], ex) == (cr.S_TEAM, 2, 2, False)


def test_n_key_no_teams_state(tmp_path):
    d = make_league(str(tmp_path / 'lg'), majs=())
    st, ex = walk(state_ctx(d), [N_KEY, N_LOWER])
    assert (st['screen'], st['cursor'], st['team'], ex) == (cr.S_TEAM, 0, 0, False)


@need_fonts
@pytest.mark.parametrize('key', [N_KEY, N_LOWER], ids=['N', 'n'])
def test_n_key_frames_match_c(tmp_path, key):
    base = stadium_league(str(tmp_path / 'base'))
    r = run_pair(tmp_path, [DOWN, key], base)
    assert r.st['screen'] == cr.S_NT
    assert_same_frame(r.fb_c, r.fb_py, 'N on DETROIT, key %d' % key)


@need_fonts
def test_n_key_no_teams_frames_match_c(tmp_path):
    base = make_league(str(tmp_path / 'base'), majs=())
    r = run_pair(tmp_path, [N_KEY, N_LOWER], base)
    assert r.st['screen'] == cr.S_TEAM
    assert_same_frame(r.fb_c, r.fb_py, 'N with no teams')


# ---------------------------------------------------------------- UI parity
@need_fonts
@pytest.mark.parametrize('label, keys, kind', UI_CASES, ids=[c[0] for c in UI_CASES])
def test_ui_parity_key_sequences(tmp_path, label, keys, kind):
    if kind == 'stadium':
        base = stadium_league(str(tmp_path / 'base'))
    else:
        base = make_league(str(tmp_path / 'base'), majs=())
    r = run_pair(tmp_path, keys, base)
    assert_same_frame(r.fb_c, r.fb_py, label)
    assert_no_out_file(r.cl)


# ---------------------------------------------------------------- 13 and 3 char limits
def test_limit_13_name_state(tmp_path):
    ctx = state_ctx(stadium_league(str(tmp_path / 'lg')))
    st, _ = walk(ctx, [N_KEY] + typed('abcdefghijklmnopqrstuvwxyz'))
    assert st['nt']['name'] == 'ABCDEFGHIJKLM'
    st, _ = walk(ctx, [SPACE, DOT, ord('z')], st)
    assert st['nt']['name'] == 'ABCDEFGHIJKLM'            # full: space, dot and letters are dropped
    assert cr._list_view(st, ctx)[2][0] == ('NAME', 'ABCDEFGHIJKLM')   # no caret at 13


@need_fonts
def test_limit_13_name_frames_match_c(tmp_path):
    base = stadium_league(str(tmp_path / 'base'))
    keys = [N_KEY] + typed('abcdefghijklmnopqrstuvwxyz') + [SPACE, DOT, BACK] + typed('zz')
    r = run_pair(tmp_path, keys, base)
    # 26 letters stop at 13; space and dot are dropped at the limit; BACKSPACE frees one place
    assert r.st['nt']['name'] == 'ABCDEFGHIJKLZ'
    assert_same_frame(r.fb_c, r.fb_py, 'NAME at the 13 char limit')


def test_limit_3_abbr_state(tmp_path):
    ctx = state_ctx(stadium_league(str(tmp_path / 'lg')))
    st, _ = walk(ctx, [N_KEY, DOWN] + typed('abcd'))
    assert st['nt']['abbr'] == 'ABC'
    st, _ = walk(ctx, [BACK], st)
    assert st['nt']['abbr'] == 'AB'
    st, _ = walk(ctx, typed('z9.'), st)
    assert st['nt']['abbr'] == 'ABZ'                       # a digit and a dot are not ABBR letters
    st, _ = walk(ctx, [BACK] * 5, st)
    assert st['nt']['abbr'] == '' and st['nt']['name'] == ''


@need_fonts
def test_limit_3_abbr_frames_match_c(tmp_path):
    base = stadium_league(str(tmp_path / 'base'))
    r = run_pair(tmp_path, [N_KEY, DOWN] + typed('abcdef') + [BACK] + typed('q9'), base)
    assert r.st['nt']['abbr'] == 'ABQ'
    assert_same_frame(r.fb_c, r.fb_py, 'ABBR at the 3 char limit')


# ---------------------------------------------------------------- wraps
def trace(ctx, st, keys, field):
    """The value of one NT field after each key."""
    vals = []
    for k in keys:
        st, _ = walk(ctx, [k], st)
        vals.append(st['nt'][field])
    return vals, st


def test_wrap_state_colours_and_stadium(tmp_path):
    ctx = state_ctx(stadium_league(str(tmp_path / 'lg')))
    st, _ = walk(ctx, [N_KEY, DOWN, DOWN])                   # row 2, MAIN COLOR, NAVY (1)
    mains, st = trace(ctx, st, [LEFT, LEFT, RIGHT, RIGHT, RIGHT], 'main')
    assert mains == [0, 15, 0, 1, 2]                        # wraps below 0 and above 15
    st, _ = walk(ctx, [DOWN], st)                            # row 3, ACCENT COLOR, RED (8)
    accents, st = trace(ctx, st, [RIGHT] * 9 + [LEFT] * 2, 'accent')
    assert accents[8] == 1 and accents[-1] == 15
    st, _ = walk(ctx, [DOWN, DOWN], st)                      # row 5 (CREATE); back to 4
    st, _ = walk(ctx, [UP], st)
    assert st['cursor'] == 4 and st['nt']['stad'] == 0       # BOS's own ASTRO, index 0
    stads, _st = trace(ctx, st, [LEFT, LEFT, RIGHT, RIGHT, RIGHT], 'stad')
    assert stads == [2, 1, 2, 0, 1]                          # ASTRO, grass, Big1: wraps both ways


@need_fonts
@pytest.mark.parametrize('label, keys', [
    ('main', [N_KEY, DOWN, DOWN, LEFT, LEFT, RIGHT, RIGHT, RIGHT]),
    ('accent', [N_KEY, DOWN, DOWN, DOWN] + [RIGHT] * 9 + [LEFT] * 2),
    ('stadium', [N_KEY] + [DOWN] * 4 + [LEFT, LEFT, RIGHT, RIGHT, RIGHT]),
], ids=['main', 'accent', 'stadium'])
def test_wrap_frames_match_c(tmp_path, label, keys):
    base = stadium_league(str(tmp_path / 'base'))
    r = run_pair(tmp_path, keys, base)
    assert_same_frame(r.fb_c, r.fb_py, 'cycle past the wrap: ' + label)


# ---------------------------------------------------------------- palette ramp
def test_palette_ramp_hand_computed():
    assert [cr.PALETTE[i][0] for i in (0, 1, 15)] == ['BLACK', 'NAVY', 'WHITE']
    assert cr.ramp(0) == BLACK_RAMP
    assert cr.ramp(1) == NAVY_RAMP
    assert cr.ramp(15) == WHITE_RAMP


@need_fonts
def test_palette_ramp_frames_match_c(tmp_path):
    """MAIN goes to BLACK (LEFT from NAVY) and ACCENT to WHITE (RIGHT seven times from RED). The
    form frames match, and after CREATE both sides write the hand-computed ramps into the new
    V20."""
    base = ct_league(str(tmp_path / 'base'))
    form = [DOWN, N_KEY] + typed('new team') + [DOWN] + typed('ntm') + [DOWN, LEFT, DOWN] \
        + [RIGHT] * 7
    r = run_pair(tmp_path, form, base)
    assert (r.st['nt']['main'], r.st['nt']['accent']) == (0, 15)
    assert_same_frame(r.fb_c, r.fb_py, 'form with BLACK main and WHITE accent')
    r = run_pair(tmp_path, form + [DOWN, DOWN, ENTER], base)
    assert r.st['msg'] == 'TEAM CREATED'
    assert_same_frame(r.fb_c, r.fb_py, 'CREATE with BLACK main and WHITE accent')
    assert tct.snap(r.cl) == tct.snap(r.pl)
    for d in (r.pl, r.cl):
        assert v20_colours(os.path.join(d, 'CLASALE4.V20')) == (BLACK_RAMP, WHITE_RAMP)
    assert_no_out_file(r.cl)


# ---------------------------------------------------------------- CREATE: refusals
@need_fonts
@pytest.mark.parametrize('label, name, abbr, edit, footer', REFUSALS,
                         ids=[c[0] for c in REFUSALS])
def test_refusal_parity(tmp_path, label, name, abbr, edit, footer):
    base = ct_league(str(tmp_path / 'base'))
    if edit is not None:
        edit(base)
    before = tct.snap(base)
    r = run_pair(tmp_path, create_keys(name, abbr), base)
    assert r.st['msg'] == footer
    assert (r.st['screen'], r.st['cursor']) == (cr.S_NT, 5)
    assert_same_frame(r.fb_c, r.fb_py, label)
    assert tct.snap(r.pl) == before          # the Python refusal wrote nothing
    assert tct.snap(r.cl) == tct.snap(r.pl)  # the C league is byte equal to the Python league
    assert_no_out_file(r.cl)


# ---------------------------------------------------------------- CREATE: the good form
@need_fonts
def test_good_create_parity(tmp_path):
    base = ct_league(str(tmp_path / 'base'))
    tcn.set_stadium(base, 'clasale1', b'ASTRO')      # ALPHA's ASTRO joins the stadium list
    # BRAVO: name, abbr, MAIN RIGHT x2 (NAVY to SKY), ACCENT LEFT x2 (RED to PURPLE), STADIUM
    # RIGHT (grass to ASTRO), CREATE
    keys = [DOWN, N_KEY] + typed('new team') + [DOWN] + typed('ntm') \
        + [DOWN, RIGHT, RIGHT, DOWN, LEFT, LEFT, DOWN, RIGHT, DOWN, ENTER]
    r = run_pair(tmp_path, keys, base)
    assert (r.st['screen'], r.st['msg']) == (cr.S_SLOT, 'TEAM CREATED')
    assert_same_frame(r.fb_c, r.fb_py, 'good CREATE: slot list of the new team')
    assert tct.snap(r.cl) == tct.snap(r.pl)          # every file, the new V20 and TEAMID.DAT too
    assert 'CLASALE4.V20' in tct.snap(r.cl)
    assert_no_out_file(r.cl)
    for d in (r.pl, r.cl):
        path = os.path.join(d, 'CLASALE4.V20')
        with open(path, 'rb') as fh:
            team = v20.Team(fh.read())
        assert (team.name, team.abbr, team.stadium) == ('NEW TEAM', 'NTM', 'ASTRO')
        assert v20_colours(path) == (cr.ramp(3), cr.ramp(6))


@need_fonts
def test_refused_create_then_corrected_create_parity(tmp_path):
    """The session seed: a CREATE that create_team refuses (duplicate name, bad-form) still steps
    the seed, and an empty-name press steps it not at all. The corrected CREATE after them must
    write the same new team on both sides, so both sides must step the seed in the same places."""
    base = ct_league(str(tmp_path / 'base'))
    keys = create_keys('ALPHA', 'NTM') \
        + [UP] * 5 + [BACK] * 5 + [DOWN] * 5 + [ENTER] \
        + [UP] * 5 + typed('NEW TEAM') + [DOWN] * 5 + [ENTER]
    r = run_pair(tmp_path, keys, base)
    assert (r.st['screen'], r.st['msg']) == (cr.S_SLOT, 'TEAM CREATED')
    assert_same_frame(r.fb_c, r.fb_py, 'corrected CREATE after two refusals')
    assert tct.snap(r.cl) == tct.snap(r.pl)
    assert 'CLASALE4.V20' in tct.snap(r.cl)
    assert_no_out_file(r.cl)


@need_fonts
def test_missing_create_program_create_failed(tmp_path):
    """/CTEAM: names a program that does not exist. The C footer shows CREATE FAILED, the league dir
    is unchanged, CTEAM.OUT is absent, and the form is kept: one more key (UP, row 4) clears the
    message and gives the frame of the same form with the message cleared."""
    base = ct_league(str(tmp_path / 'base'))
    before = tct.snap(base)
    missing = os.path.join(str(tmp_path), 'no_such_dir', 'create_team_host')
    work = tempfile.mkdtemp(dir=str(tmp_path))
    cl = os.path.join(work, 'c_league')
    ref = os.path.join(work, 'ref_league')
    shutil.copytree(base, cl)
    shutil.copytree(base, ref)
    anms = make_anms(os.path.join(work, 'anms'))
    form = [DOWN, N_KEY] + typed('NEW TEAM') + [DOWN] + typed('NTM') + [DOWN] * 4
    ctx = cr.load_ctx(ref, FILES, anms)
    st_form, _ = walk(ctx, form)                 # the form, CREATE not pressed
    fail = dict(st_form, msg='CREATE FAILED')
    fb_fail = bytes(cr.render(fail, ctx))
    fb1 = run_c(work, cl, form + [ENTER], anms, cteam=missing)
    assert_same_frame(fb1, fb_fail, 'CREATE FAILED footer')
    assert tct.snap(cl) == before
    assert_no_out_file(cl)
    kept, _ = cr.step(fail, UP, ctx)
    assert kept['msg'] == 0 and kept['cursor'] == 4 and kept['nt'] == st_form['nt']
    fb2 = run_c(work, cl, form + [ENTER, UP], anms, cteam=missing)
    assert_same_frame(fb2, bytes(cr.render(kept, ctx)), 'form kept, msg cleared')
    assert tct.snap(cl) == before
    assert_no_out_file(cl)
