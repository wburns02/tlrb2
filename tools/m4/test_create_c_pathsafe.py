"""C72c: NEW TEAM CREATE refuses a program, league or anms path that holds a shell metacharacter.

Positive control: on the commit before nt_path_safe (f8ff8c3 / a4edcaf create.c) the shell line runs
`X&touch PWNED`, so test_cteam_path_with_ampersand_is_not_run fails on the PWNED existence assert.
"""
import os
import subprocess
import tempfile

import test_create_c as t


def _walk_to_create(tmp, cteam, league_name='lg'):
    work = tempfile.mkdtemp(dir=str(tmp))
    league = t.make_league(os.path.join(work, league_name))
    anms = t.make_anms(os.path.join(work, 'anms'))
    pwned = os.path.join(work, 'PWNED')
    argv = [t.HOST, '/CTEAM:' + cteam.replace('@PWNED@', pwned)]
    # N opens the form, A is the name, ENTER, B C is the abbr, then ENTER four times to row 5 and once more to run CREATE
    keys = [ord('n'), ord('A'), 13, ord('B'), ord("C"), 13, 13, 13, 13, 13]
    argv.append('/KEYS:' + t.toks(keys))
    argv.append('/RAW:' + os.path.join(work, 'frame.raw'))
    argv += [league, t.FILES, anms]
    r = subprocess.run(argv, capture_output=True, text=True, timeout=300, cwd=work)
    return r, pwned, league


def test_cteam_path_with_ampersand_is_not_run(tmp_path):
    r, pwned, league = _walk_to_create(tmp_path, '/nonexistent/x&touch @PWNED@')
    assert r.returncode == 0, r.stderr
    assert not os.path.exists(pwned)
    assert not os.path.exists(os.path.join(league, 'CTEAM.OUT'))


def test_cteam_path_with_redirect_is_not_run(tmp_path):
    r, pwned, league = _walk_to_create(tmp_path, '/nonexistent/x>@PWNED@')
    assert r.returncode == 0, r.stderr
    assert not os.path.exists(pwned)
