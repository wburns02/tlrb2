#!/usr/bin/env python3
"""C72e: every program the game shell runs is installed wherever CREATE.EXE is.

NEW TEAM (CREATE.EXE) runs CTEAM.EXE through system(), so an install without CTEAM.EXE shows
"TEAM REFUSED" / a missing program on real DOS. The two installers are the rig's setup_fresh
(dynasty_gate.py) and web/deploy.sh; both must carry the same EXE set.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import dynasty_gate  # noqa: E402

TOOLS = os.path.dirname(os.path.dirname(HERE))      # tools/
REPO = os.path.dirname(TOOLS)
DEPLOY = os.path.join(REPO, 'web', 'deploy.sh')


def deploy_exes():
    src = open(DEPLOY).read()
    m = re.search(r'^for e in ([^;]+); do', src, re.M)
    assert m, 'deploy.sh copy loop not found'
    return m.group(1).split()


def test_gate_installs_cteam():
    assert 'create_team_c/CTEAM.EXE' in dynasty_gate.INSTALL_EXES


def test_deploy_installs_cteam():
    assert 'create_team_c/CTEAM.EXE' in deploy_exes()


def test_installers_carry_the_same_exes():
    assert sorted(deploy_exes()) == sorted(dynasty_gate.INSTALL_EXES)


def test_every_installed_exe_is_tracked_and_present():
    for rel in dynasty_gate.INSTALL_EXES:
        p = os.path.join(TOOLS, 'm4', rel)
        assert os.path.isfile(p), rel
        r = subprocess.run(['git', 'ls-files', '--error-unmatch', p], cwd=REPO,
                           capture_output=True)
        assert r.returncode == 0, f'{rel} is not tracked: a clean checkout cannot install it'


def test_copy_exes_puts_cteam_beside_create(tmp_path):
    dynasty_gate.copy_exes(str(tmp_path))
    assert (tmp_path / 'CREATE.EXE').is_file()
    assert (tmp_path / 'CTEAM.EXE').is_file()
    assert (tmp_path / 'CTEAM.EXE').read_bytes()[:2] == b'MZ'


def test_setup_fresh_uses_copy_exes():
    src = open(os.path.join(HERE, 'dynasty_gate.py')).read()
    body = src[src.index('def setup_fresh'):src.index('def launch')]
    assert 'copy_exes(install)' in body
