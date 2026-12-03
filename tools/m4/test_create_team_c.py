#!/usr/bin/env python3
"""C72b parity: the C port (create_team_c/create_team.c, host binary create_team_host) against the
Python reference (create_team.py). Each scenario builds one league dir, copies it, runs the reference
on one copy and the host binary on the other, then compares the status line and EVERY file of the
dir (names and exact bytes). Run:  python3 -m pytest -q tools/m4/test_create_team_c.py
The host binary is built by create_team_c/build_create_team.py; the fixture build below runs it, so
nothing skips when gcc is present. The OpenWatcom DOS build test skips only without /mnt/nvme/tools/openwatcom."""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import pytest

import create_team as ct
import rosters
import teamids
import test_create_team as tc

CDIR = os.path.join(HERE, 'create_team_c')
HOST = os.path.join(CDIR, 'create_team_host')
WATCOM = '/mnt/nvme/tools/openwatcom'


@pytest.fixture(scope='session')
def host():
    subprocess.run([sys.executable, os.path.join(CDIR, 'build_create_team.py'), '--host-only'],
                   check=True, cwd=CDIR)
    assert os.path.exists(HOST)
    return HOST


def ramp(r):
    return ','.join(str(v) for t in r for v in t)


def run_host(host, d, f, seed, anms=None):
    cmd = [host, d, str(seed), str(f['replace'][0]), str(f['replace'][1]), f['name'], f['abbr'],
           f.get('stadium', 'grass'), ramp(f['main']), ramp(f['accent'])]
    if anms:
        cmd.append(anms)
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
    assert p.returncode in (0, 1), (p.returncode, p.stderr)
    return p.returncode, p.stdout.strip()


def py_line(res):
    if res['status'] != 'ok':
        return res['status']
    return 'ok %s %d %d %d' % (res['stem'], res['id'], res['slot'], res['league'])


def parity(host, tmp_path, build, f=None, seed=5, anms=None):
    a = str(tmp_path / 'py')
    build(a)
    b = str(tmp_path / 'c')
    shutil.copytree(a, b)
    f = f or tc.form()
    res = ct.create_team(a, f, seed, anms_dir=anms)
    rc, line = run_host(host, b, f, seed, anms)
    assert line == py_line(res), (line, res)
    assert rc == (0 if res['status'] == 'ok' else 1)
    sa, sb = tc.snap(a), tc.snap(b)
    assert sorted(sa) == sorted(sb), (sorted(sa), sorted(sb))
    for n in sorted(sa):
        assert sa[n] == sb[n], n
    return res


def lg(**kw):
    return lambda d: tc.make_league(d, **kw)


# ----------------------------------------------------------------------------- the happy paths
@pytest.mark.parametrize('seed', [0, 1, 5, 99, 4660, 65535])
def test_ok_seeds(host, tmp_path, seed):
    r = parity(host, tmp_path, lg(), seed=seed)
    assert r['status'] == 'ok'


@pytest.mark.parametrize('rep', [(0, 0), (0, 1), (0, 2), (0, 8), (1, 0), (1, 1), (1, 8)])
def test_ok_every_team(host, tmp_path, rep):
    assert parity(host, tmp_path, lg(), f=tc.form(replace=rep), seed=21)['status'] == 'ok'


@pytest.mark.parametrize('day', [0, 7, 0xf3])
def test_ok_days(host, tmp_path, day):
    parity(host, tmp_path, lg(day=day))


def test_ok_with_existing_table(host, tmp_path):
    parity(host, tmp_path, lg(table=True))


def test_ok_three_divisions_header_values(host, tmp_path):
    f = tc.form(name='A B.C', abbr='AB', stadium='ASTRO', main=[(200, 64, -1)] * 8)
    parity(host, tmp_path, lg(nd=3), f=f)


def test_ok_default_stadium(host, tmp_path):
    f = tc.form()
    del f['stadium']
    parity(host, tmp_path, lg(), f=f)


REAL_SNAP = '/mnt/nvme/tlrb2/snaps/m3_end/TEAMS/CLASSIC'
if os.path.isdir(REAL_SNAP):            # defined only where the snapshot exists (sandbox has no /mnt/nvme data)
    def test_ok_real_snapshot(host, tmp_path):
        parity(host, tmp_path, lambda d: shutil.copytree(REAL_SNAP, d), f=tc.form(replace=(0, 3)))


def test_ok_faces_from_anms_dir(host, tmp_path):
    anms = tmp_path / 'ANMS'
    anms.mkdir()
    (anms / 'PORTRAIT.ANM').write_bytes(bytes([60, 0]) + b'\0' * 10)
    (anms / 'FACEGRP.DAT').write_bytes(bytes([i % 3 for i in range(60)]))
    parity(host, tmp_path, lg(), anms=str(anms))
    # a bad ANMS dir falls back to the default table, same as the reference
    bad = tmp_path / 'BAD'
    bad.mkdir()
    (bad / 'PORTRAIT.ANM').write_bytes(b'\1')
    shutil.rmtree(tmp_path / 'py')
    shutil.rmtree(tmp_path / 'c')
    parity(host, tmp_path, lg(), anms=str(bad))


# ----------------------------------------------------------------------------- table and stem
def test_ok_retired_stem_in_table(host, tmp_path):
    def build(d):
        tc.make_league(d, table=True)
        tab = bytearray(open(os.path.join(d, 'TEAMID.DAT'), 'rb').read())
        tab[8 * 20:8 * 20 + 8] = b'clasale4'
        tab[8 * 5:8 * 5 + 8] = b'oldteam\0'
        open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(bytes(tab))
    assert parity(host, tmp_path, build)['stem'] == 'clasale5'


def test_ok_short_table_is_replaced_by_make_table(host, tmp_path):
    def build(d):
        tc.make_league(d)
        open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(b'short')
    parity(host, tmp_path, build)


def test_ok_existing_v20_any_case_skipped(host, tmp_path):
    def build(d):
        tc.make_league(d)
        open(os.path.join(d, 'ClasAle4.v20'), 'wb').write(b'x')
    assert parity(host, tmp_path, build)['stem'] == 'clasale5'


def test_no_stem(host, tmp_path):
    def build(d):
        tc.make_league(d)
        for n in range(4, 10):
            open(os.path.join(d, 'CLASALE%d.V20' % n), 'wb').write(b'x')
    assert parity(host, tmp_path, build)['status'] == 'no-stem'


def test_no_id(host, tmp_path):
    def build(d):
        tc.make_league(d, table=True)
        tab = bytearray(open(os.path.join(d, 'TEAMID.DAT'), 'rb').read())
        for k in range(16):
            if tab[8 * k] == 0:
                tab[8 * k:8 * k + 8] = (b'zz%d' % k).ljust(8, b'\0')
        open(os.path.join(d, 'TEAMID.DAT'), 'wb').write(bytes(tab))
    assert parity(host, tmp_path, build)['status'] == 'no-id'


# ----------------------------------------------------------------------------- pools
def test_pool_lowest_free_slots(host, tmp_path):
    def build(d):
        tc.make_league(d)
        pool = bytearray(rosters.pool_blank(tc.read_team(d, 'clasale1')))
        for s in (0, 1, 16, 17, 18):
            pool[tc.HDR + tc.REC * s] = ord('Z')
            pool[tc.HDR + tc.REC * (s + 40)] = ord('Z')
        open(os.path.join(d, 'POOL1.V20'), 'wb').write(bytes(pool))
    parity(host, tmp_path, build)


def test_pool_second_pool_and_wrong_size(host, tmp_path):
    def build(d):
        tc.make_league(d)
        full = bytearray(rosters.pool_blank(tc.read_team(d, 'clasale1')))
        for s in range(80):
            full[tc.HDR + tc.REC * s] = ord('Z')
        open(os.path.join(d, 'POOL1.V20'), 'wb').write(bytes(full))
        open(os.path.join(d, 'POOL2.V20'), 'wb').write(b'short')
    parity(host, tmp_path, build)


@pytest.mark.parametrize('half', [range(80), range(16)])
def test_pool_full(host, tmp_path, half):
    def build(d):
        tc.make_league(d)
        full = bytearray(rosters.pool_blank(tc.read_team(d, 'clasale1')))
        for s in half:
            full[tc.HDR + tc.REC * s] = ord('Z')
        for n in (1, 2, 3, 4):
            open(os.path.join(d, 'POOL%d.V20' % n), 'wb').write(bytes(full))
    assert parity(host, tmp_path, build)['status'] == 'pool'


def test_pool_vacant_slots_and_years(host, tmp_path):
    def build(d):
        tc.make_league(d)
        img = bytearray(tc.read_team(d, 'clasale2'))
        for s in (3, 20):
            rosters.vacate(img, s)
        for s in range(80):
            img[tc.HDR + tc.REC * s + 141] = 3
        open(os.path.join(d, 'CLASALE2.V20'), 'wb').write(bytes(img))
    parity(host, tmp_path, build)


# ----------------------------------------------------------------------------- refusals
@pytest.mark.parametrize('day', [1, 6, 8, 0x80, 0xf2, 0xf4, 0xff])
def test_season_under_way(host, tmp_path, day):
    assert parity(host, tmp_path, lg(day=day))['status'] == 'season-under-way'


def test_no_league(host, tmp_path):
    def build(d):
        os.makedirs(d)
        open(os.path.join(d, 'X.MAJ'), 'wb').write(b'\0' * 100)
    assert parity(host, tmp_path, build)['status'] == 'no-league'


def test_no_league_empty_dir(host, tmp_path):
    assert parity(host, tmp_path, lambda d: os.makedirs(d))['status'] == 'no-league'


@pytest.mark.parametrize('rep', [(0, 5), (0, 15), (1, 2), (2, 0), (0, 24), (0, -1)])
def test_no_team(host, tmp_path, rep):
    assert parity(host, tmp_path, lg(), f=tc.form(replace=rep))['status'] == 'no-team'


def test_no_team_old_v20_missing(host, tmp_path):
    def build(d):
        tc.make_league(d)
        os.remove(os.path.join(d, 'CLASALE2.V20'))
    assert parity(host, tmp_path, build)['status'] == 'no-team'


@pytest.mark.parametrize('kw', [
    {'name': 'new team'}, {'name': ''}, {'name': '   '}, {'name': 'A' * 14}, {'name': 'NEW-TEAM'},
    {'abbr': 'N'}, {'abbr': 'NTMX'}, {'abbr': 'ntm'}, {'abbr': 'N1M'},
    {'stadium': ''}, {'stadium': 'x' * 9}, {'stadium': 'bad/name'}, {'stadium': 'a b'},
    {'name': 'ALPHA'}, {'name': 'FOXTROT'}, {'abbr': 'ALP'}, {'abbr': 'GOL'},
    {'name': 'NEW TEAM', 'abbr': 'BRA'},
    {'name': 'NEW TEAM\n'}, {'abbr': 'NTM\n'}, {'stadium': 'grass\n'},
])
def test_bad_form(host, tmp_path, kw):
    assert parity(host, tmp_path, lg(), f=tc.form(**kw))['status'] == 'bad-form'


def test_check_order_bad_form_before_season_under_way(host, tmp_path):
    r = parity(host, tmp_path, lg(day=5), f=tc.form(name='ALPHA'))
    assert r['status'] == 'bad-form'


def test_check_order_no_team_before_bad_form(host, tmp_path):
    r = parity(host, tmp_path, lg(), f=tc.form(replace=(0, 5), name='ALPHA'))
    assert r['status'] == 'no-team'


# ----------------------------------------------------------------------------- DOS build
if os.path.isdir(WATCOM):               # defined only where OpenWatcom is installed
    def test_dos_build_compiles(tmp_path):
        r = subprocess.run([sys.executable, os.path.join(CDIR, 'build_create_team.py'), '--dos-only'],
                           cwd=CDIR, capture_output=True, text=True, timeout=600)
        assert r.returncode == 0, r.stdout + r.stderr
        assert os.path.exists(os.path.join(CDIR, 'CTEAM.EXE'))
