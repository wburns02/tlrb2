#!/usr/bin/env python3
"""C72e: a created team plays. NEW TEAM's rookies carry the C11 ratings-implied stat line, not the C4
placeholder line (batters AB 40 and nothing else), because BACK drives a batter's hitting from the
roster-half stat line. On the rig (2026-12-03, clean install) a created team of placeholder rookies went
0-162: 25 hits in about 4,500 AB, 16 runs in 162 games. create.py (CREATE A PLAYER) already filled the line;
create_team.fill_empty did not. Run:
  python3 -m pytest -q tools/m4/test_create_team_statline.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

import create_team as ct  # noqa: E402
import rollover  # noqa: E402
import rookies  # noqa: E402
import statline  # noqa: E402

HDR, REC = ct.HEADER_LEN, ct.RECORD_LEN


def filled(seed, year=100):
    img = bytearray(ct.IMAGE_LEN)
    rng = rollover.Rng(seed)
    ct.fill_empty(img, year, rng, rookies.RookieGen(rng, faces=rookies.load_faces(None)))
    return img


def rec(img, i):
    return img[HDR + REC * i:HDR + REC * (i + 1)]


def test_no_roster_record_is_a_placeholder_line():
    for seed in (1, 3, 9):
        img = filled(seed)
        bad = [i for i in range(40) if statline.is_placeholder(rec(img, i))]
        assert not bad, (seed, bad)


def test_roster_half_line_is_the_one_the_ratings_imply():
    img = filled(3)
    for i in range(40):
        r = bytearray(rec(img, i))
        again = bytearray(r)
        statline.fill(again)
        assert bytes(again) == bytes(r), i          # fill is idempotent on its own output


def test_batters_hit_about_what_a_ballplayer_hits():
    """The measurable symptom: team batting average of the 24 batters. Placeholder rookies gave .000."""
    img = filled(3)
    ab = h = 0
    for i in range(16, 40):
        r = rec(img, i)
        ab += r[37] | r[38] << 8
        ab += r[39] | r[40] << 8
        h += r[41] | r[42] << 8
        h += r[43] | r[44] << 8
    assert ab >= 24 * 300
    assert 0.17 <= h / ab <= 0.37, (h, ab)


def test_season_half_is_the_roster_record_with_every_season_stat_byte_zero():
    img = filled(3)
    zero = set(statline.SEASON_STAT_BYTES)
    for i in range(40):
        r, t = rec(img, i), rec(img, i + 40)
        for off in range(ct.RECORD_LEN):
            assert t[off] == (0 if off in zero else r[off]), (i, off)
