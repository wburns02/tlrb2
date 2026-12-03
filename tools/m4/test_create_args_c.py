#!/usr/bin/env python3
"""C72d: the CTEAM argument file (@ARGFILE). Run:
  python3 -m pytest -q tools/m4/test_create_args_c.py

Why: real DOS fails system() for a line over about 123 bytes (measured on the rig 2026-12-03 with
a probe: 123 runs, 124 returns -1). The old NEW TEAM line was 201 to 244 bytes for every form, so
CREATE reported CREATE FAILED on DOS for every team. CREATE now writes LEAGUE/CTEAM.ARG (one argument
per line) and runs `CTEAM @LEAGUE\\CTEAM.ARG > LEAGUE\\CTEAM.OUT`.

BASE COMMIT: ec0b229. There create_team_host has no @ARGFILE form (it exits 2 with a usage line) and
create_host runs the nine arguments on one line, so every test here that runs the C code fails there.
The two length tests pin the arithmetic (new line under 123, old line over 123).
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import pytest  # noqa: E402

import test_create_c as tcc  # noqa: E402  (importing it builds create_host)
import test_create_newteam_c as tn  # noqa: E402
import test_create_team as tct  # noqa: E402
import test_create_team_c as ttc  # noqa: E402
from m4.test_create import make_anms, need_fonts, FILES  # noqa: E402

CDIR = os.path.join(HERE, 'create_c')
TDIR = os.path.join(HERE, 'create_team_c')
DOS_LIMIT = 123                     # the longest system() line on real DOS (rig probe, 2026-12-03)
WORST_RAMP = ','.join(str(v) for v in (63,) * 12 + (60,) * 3 + (45,) * 3 + (30,) * 3 + (15,) * 3)


def old_line(lgdir, cteam='CTEAM.EXE', anms='ANMS'):
    """The one line form of C72c with the largest form: 13 char name, 3 char abbr, 8 char stadium,
    two 71 byte ramps, a 10 digit seed and the longest L and slot."""
    out = lgdir + '\\CTEAM.OUT'
    return '%s %s %d %d %d "%s" "%s" %s %s %s %s > %s' % (
        cteam, lgdir, 2147483647, 1, 15, 'M' * 13, 'MMM', 'ASTRODOM', WORST_RAMP, WORST_RAMP, anms,
        out)


def new_line(lgdir, cteam='CTEAM.EXE'):
    return '%s @%s\\CTEAM.ARG > %s\\CTEAM.OUT' % (cteam, lgdir, lgdir)


# ---------------------------------------------------------------- the length arithmetic
def test_old_line_is_over_the_dos_limit_for_the_shortest_league_dir():
    """Positive control: the C72c form is over 123 bytes even with a 1 character league dir."""
    assert len(old_line('L')) > DOS_LIMIT
    assert 244 <= len(old_line('TEAMS\\CLASSIC')) <= 245   # the rig run line was 244 (one digit slot)


def test_new_line_fits_for_every_game_league_dir():
    """TEAMS\\<8 char stem> is the longest league dir the game makes (create.c lg_path)."""
    assert len(new_line('TEAMS\\CLASSIC')) < DOS_LIMIT
    assert len(new_line('TEAMS\\12345678')) <= 71
    # the longest league dir that still fits with CTEAM.EXE as the program
    n = max(k for k in range(1, 100) if len(new_line('x' * k)) <= DOS_LIMIT)
    assert n == 44


# ---------------------------------------------------------------- the C create_team program
@pytest.fixture(scope='session')
def host():
    subprocess.run([sys.executable, os.path.join(TDIR, 'build_create_team.py'), '--host-only'],
                   check=True, cwd=TDIR)
    return ttc.HOST


@pytest.fixture(scope='session')
def old_host(tmp_path_factory):
    """create_team_host built from the C72c source (git ec0b229): it has no @ARGFILE form."""
    root = str(tmp_path_factory.mktemp('oldhost'))
    for n in ('rosters_c', 'statline.h', 'realign.h', 'league.h', 'repair.h'):
        os.symlink(os.path.join(HERE, n), os.path.join(root, n))
    d = os.path.join(root, 'create_team_c')
    os.makedirs(d)
    src = subprocess.run(['git', 'show', 'ec0b229:tools/m4/create_team_c/create_team.c'],
                         capture_output=True, cwd=HERE, check=True).stdout
    shutil.copy2(os.path.join(TDIR, 'rookie_names.h'), d)
    with open(os.path.join(d, 'create_team.c'), 'wb') as fh:
        fh.write(src)
    out = os.path.join(d, 'old_host')
    subprocess.run(['gcc', '-std=c99', '-O1', '-o', out, 'create_team.c'], check=True, cwd=d)
    return out


def arg_lines(f, seed, d, anms=None, nl='\n', last_nl=True):
    args = [d, str(seed), str(f['replace'][0]), str(f['replace'][1]), f['name'], f['abbr'],
            f.get('stadium', 'grass'), ttc.ramp(f['main']), ttc.ramp(f['accent'])]
    if anms:
        args.append(anms)
    text = nl.join(args) + (nl if last_nl else '')
    return text.encode('latin-1')


def run_at(host, work, content):
    p = os.path.join(work, 'ARGS.TXT')
    with open(p, 'wb') as fh:
        fh.write(content)
    return subprocess.run([host, '@' + p], capture_output=True, text=True, timeout=60)


@pytest.mark.parametrize('nl,last_nl', [('\n', True), ('\r\n', True), ('\n', False), ('\r\n', False)])
def test_at_file_equals_direct_arguments(host, tmp_path, nl, last_nl):
    f = tct.form()
    a, b = str(tmp_path / 'direct'), str(tmp_path / 'viafile')
    tct.make_league(a)
    shutil.copytree(a, b)
    rc, line = ttc.run_host(host, a, f, 5)
    r = run_at(host, str(tmp_path), arg_lines(f, 5, b, nl=nl, last_nl=last_nl))
    assert (r.returncode, r.stdout.strip()) == (rc, line), r.stderr
    assert line.startswith('ok ')
    sa, sb = tct.snap(a), tct.snap(b)
    assert sorted(sa) == sorted(sb)
    for n in sa:
        assert sa[n] == sb[n], n


def test_at_file_with_the_anms_argument(host, tmp_path):
    f = tct.form()
    d = str(tmp_path / 'lg')
    tct.make_league(d)
    anms = make_anms(str(tmp_path / 'anms'))
    r = run_at(host, str(tmp_path), arg_lines(f, 5, d, anms=anms))
    assert r.returncode == 0 and r.stdout.startswith('ok '), (r.stdout, r.stderr)


def test_at_file_name_with_spaces_and_dot_is_one_argument(host, tmp_path):
    f = tct.form(name='A B.C', abbr='AB')
    d = str(tmp_path / 'lg')
    tct.make_league(d)
    r = run_at(host, str(tmp_path), arg_lines(f, 5, d))
    assert r.stdout.startswith('ok '), (r.stdout, r.stderr)
    with open(os.path.join(d, [n for n in os.listdir(d) if n.startswith('CLASALE') and n.endswith('.V20')
                              and tct.snap(d)[n][:5] == b'A B.C'][0]), 'rb') as fh:
        assert fh.read(5) == b'A B.C'


def test_old_program_rejects_the_at_form(old_host, tmp_path):
    """Positive control: the C72c create_team_host answers an @ARGFILE with a usage error and no
    answer line, so the same call through it fails the equality test above."""
    f = tct.form()
    d = str(tmp_path / 'lg')
    tct.make_league(d)
    r = run_at(old_host, str(tmp_path), arg_lines(f, 5, d))
    assert r.returncode == 2 and r.stdout == ''
    assert not any(n.endswith('.V20') and n not in tct.snap(d) for n in os.listdir(d))


def test_at_file_errors_exit_2_and_write_nothing(host, tmp_path):
    f = tct.form()
    d = str(tmp_path / 'lg')
    tct.make_league(d)
    before = tct.snap(d)
    good = arg_lines(f, 5, d)
    cases = {
        'missing file': None,
        'too few arguments': b'\n'.join(good.split(b'\n')[:8]) + b'\n',
        'too many arguments': good + b'x\ny\ny\n',
        'over 1024 bytes': good + b'z' * 1100,
        'empty file': b'',
    }
    for label, content in cases.items():
        if content is None:
            r = subprocess.run([host, '@' + str(tmp_path / 'nope.txt')], capture_output=True,
                               text=True, timeout=60)
        else:
            r = run_at(host, str(tmp_path), content)
        assert r.returncode == 2 and r.stdout == '', (label, r.returncode, r.stdout, r.stderr)
    assert tct.snap(d) == before


# ---------------------------------------------------------------- the CREATE side
FAKE = """#!/bin/sh
# records how CREATE ran the create_team program
{ printf 'argc=%s\\n' "$#"; for a in "$@"; do printf 'arg=%s\\n' "$a"; done; } > REC.TXT
f="${1#@}"
if [ -f "$f" ]; then cp "$f" REC.ARG; fi
echo bad-form
"""


def _setup(tmp_path):
    work = tempfile.mkdtemp(dir=str(tmp_path))
    base = tn.ct_league(os.path.join(work, 'base'))
    lgdir = os.path.join(work, 'TEAMS')
    os.makedirs(lgdir)
    league = os.path.join(lgdir, 'CLASSIC')
    shutil.copytree(base, league)
    anms = make_anms(os.path.join(work, 'anms'))
    fake = os.path.join(work, 'fake.sh')
    with open(fake, 'w') as fh:
        fh.write(FAKE)
    os.chmod(fake, 0o755)
    return work, league, anms


def _keys():
    """BRAVO: the worst form of the screen (13 char name, 3 char abbr, both colours WHITE (RIGHT x7
    from RED, LEFT x2 from NAVY wraps), the stadium cycle left alone), then CREATE."""
    L, R, D = tn.LEFT, tn.RIGHT, tn.DOWN
    return [D, tn.N_KEY] + tn.typed('M' * 13) + [D] + tn.typed('MMM') + [D, L, L, D] + [R] * 7 + \
        [D, D, tn.ENTER]


def _run_create(host_bin, work, keys, cap_free=True):
    argv = [host_bin, '/CTEAM:./fake.sh', '/KEYS:' + tcc.toks(keys), '/RAW:frame.raw',
            os.path.join('TEAMS', 'CLASSIC'), FILES, 'anms']
    return subprocess.run(argv, capture_output=True, text=True, timeout=300, cwd=work)


@need_fonts
def test_create_runs_cteam_with_one_at_argument(tmp_path):
    work, league, anms = _setup(tmp_path)
    r = _run_create(tcc.HOST, work, _keys())
    assert r.returncode == 0, r.stderr
    with open(os.path.join(work, 'REC.TXT')) as fh:
        rec = fh.read().splitlines()
    assert rec == ['argc=1', 'arg=@' + os.path.join('TEAMS', 'CLASSIC', 'CTEAM.ARG')], rec
    with open(os.path.join(work, 'REC.ARG'), 'rb') as fh:
        lines = fh.read().decode('latin-1').split('\n')
    assert lines[-1] == '' and len(lines) == 11, lines
    lg, seed, L, slot, name, abbr, stad, main, acc, anm = lines[:10]
    assert lg == os.path.join('TEAMS', 'CLASSIC')
    assert seed.isdigit() and L.isdigit() and slot.isdigit()
    assert (name, abbr, anm) == ('M' * 13, 'MMM', 'anms')
    assert main == acc and len(main.split(',')) == 24
    assert not os.path.exists(os.path.join(league, 'CTEAM.ARG'))     # removed on the way out
    assert not os.path.exists(os.path.join(league, 'CTEAM.OUT'))


def _cap_binary(tmp_path, cap):
    out = os.path.join(str(tmp_path), 'create_cap%d' % cap)
    subprocess.run(['gcc', '-std=c99', '-O1', '-DNT_CMD_MAX=%d' % cap, '-o', out, 'create.c'],
                   check=True, cwd=CDIR)
    return out


@need_fonts
def test_create_refuses_a_line_over_the_cap_and_runs_one_at_the_cap(tmp_path):
    """The cap (NT_CMD_MAX, 123 on the DOS build) is on the whole line `CTEAM @ARG > OUT`: at the
    exact length CREATE runs it, one byte shorter a cap refuses before anything is written."""
    line = './fake.sh @%s > %s' % (os.path.join('TEAMS', 'CLASSIC', 'CTEAM.ARG'),
                                    os.path.join('TEAMS', 'CLASSIC', 'CTEAM.OUT'))
    n = len(line)
    work, league, _ = _setup(tmp_path)
    ok = _run_create(_cap_binary(tmp_path, n), work, _keys())
    assert ok.returncode == 0, ok.stderr
    assert os.path.exists(os.path.join(work, 'REC.TXT'))
    os.remove(os.path.join(work, 'REC.TXT'))
    before = tct.snap(league)
    r = _run_create(_cap_binary(tmp_path, n - 1), work, _keys())
    assert r.returncode == 0, r.stderr
    assert not os.path.exists(os.path.join(work, 'REC.TXT'))        # CTEAM never ran
    assert not os.path.exists(os.path.join(league, 'CTEAM.ARG'))
    assert tct.snap(league) == before
