"""C72c: NEW TEAM CREATE runs CTEAM only for a program path made of allowlisted characters.

Positive control: with nt_path_safe removed (or a denylist of & | < > only) the shell line runs the
injected `touch PWNED` and every case below fails on the PWNED existence assert.
"""
import os
import subprocess
import tempfile

import pytest

import test_create_c as t
from m4.test_create import need_fonts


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


UNSAFE = [
    '/nonexistent/x&touch @PWNED@',
    '/nonexistent/x>@PWNED@',
    '/nonexistent/x;touch @PWNED@',
    '/nonexistent/x|touch @PWNED@',
    '/nonexistent/x`touch @PWNED@`',
    '/nonexistent/x$(touch @PWNED@)',
    '/nonexistent/x touch @PWNED@',
    "/nonexistent/x'touch @PWNED@'",
]


@need_fonts
@pytest.mark.parametrize('cteam', UNSAFE)
def test_unsafe_cteam_path_is_not_run(tmp_path, cteam):
    r, pwned, league = _walk_to_create(tmp_path, cteam)
    assert r.returncode == 0, r.stderr
    assert not os.path.exists(pwned)
    assert not os.path.exists(os.path.join(league, 'CTEAM.OUT'))
