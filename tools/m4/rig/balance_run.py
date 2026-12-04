#!/usr/bin/env python3
"""C72f T1: balance of created teams on the real game (rig).

Builds a fresh install, replaces several teams with created teams (one seed each, create_team.py, which
CTEAM.EXE matches byte for byte), plays N seasons on the rig and writes every team's record per season.
The created teams enter before the first game (day 0x07), so season 1 is their first season.

Needs its own display and log dir so it never shares a rig:
  TLRB2_RIG_DISPLAY=:198 TLRB2_RIG_LOGS=/mnt/nvme/tlrb2/work/c72f/a/logs \\
    python3 balance_run.py --work /mnt/nvme/tlrb2/work/c72f/a --seeds 1,2,3,4 --seasons 2 --out DIR
The display must be a 1024x768 Xvfb (the rig's click coordinates assume that root size); this script starts
one when the display is not up and kills it by pid at the end.

Output: OUT/records_sN.json (every team: L, slot, stem, name, wins, losses, created?) and OUT/summary.json.
"""
import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.dirname(HERE))
import dynasty_gate as g            # noqa: E402
import rig                          # noqa: E402
import season_sim                   # noqa: E402
import create                       # noqa: E402
import create_team                  # noqa: E402
import teamids                      # noqa: E402
import v20                          # noqa: E402

NAMES = ['ALAMO', 'BAYOU', 'CACTUS', 'DESERT', 'ELM CITY', 'FALCONS', 'GUSHERS', 'HORNETS', 'IRONMEN', 'JACKALS',
         'KESTRELS', 'LONGHORNS']
ABBRS = ['ALM', 'BYU', 'CAC', 'DSR', 'ELM', 'FLC', 'GSH', 'HRN', 'IRN', 'JKL', 'KST', 'LGH']


def start_xvfb(display, logs):
    if os.path.exists('/tmp/.X11-unix/X' + display.lstrip(':')):
        return None
    p = subprocess.Popen(['Xvfb', display, '-screen', '0', '1024x768x24'], stdout=open(os.path.join(logs, 'xvfb.log'), 'a'),
                         stderr=subprocess.STDOUT)
    open(os.path.join(logs, 'xvfb.pid'), 'w').write(str(p.pid))
    time.sleep(2)
    return p


def pick_targets(install, offset=0):
    """Four teams: two per league (a league has 16 stable ids and a stock one uses 14, and ids are never
    reused, so at most two replacements fit per league per install). offset shifts the picks."""
    lg = season_sim.league(install)
    maj = open(os.path.join(lg, 'CLASSIC.MAJ'), 'rb').read()
    ts = teamids.maj_teams(maj)
    out = []
    for L, picks in ((0, (1, 7)), (1, (2, 8))):
        lt = [t for t in ts if t[0] == L]
        out += [(L, lt[(p + offset) % len(lt)][1]) for p in picks]
    return out


def create_all(install, seeds, targets):
    lg = season_sim.league(install)
    made = []
    for i, (seed, (L, slot)) in enumerate(zip(seeds, targets)):
        form = {'replace': [L, slot], 'name': NAMES[i], 'abbr': ABBRS[i], 'stadium': 'grass',
                'main': create.ramp(1 + i % 14), 'accent': create.ramp(8 + i % 8)}
        res = create_team.create_team(lg, form, seed, None)
        if res['status'] != 'ok':
            sys.exit(f'create_team seed {seed} replace {L},{slot}: {res}')
        made.append({'seed': seed, 'L': L, 'slot': slot, 'stem': res['stem'], 'name': NAMES[i]})
    return made


def records(install, made):
    """Every team's (L, slot, stem, name, W, L) from the V20 headers; created teams flagged."""
    lg = season_sim.league(install)
    maj = open(os.path.join(lg, 'CLASSIC.MAJ'), 'rb').read()
    mk = {m['stem']: m for m in made}
    out = []
    for L, slot, stem in teamids.maj_teams(maj):
        s = stem.rstrip(b'\0').decode('latin-1')
        p = os.path.join(lg, s.upper() + '.V20')
        t = v20.Team(open(p, 'rb').read())
        wins, losses = t.header[0x26], t.header[0x27]
        out.append({'L': L, 'slot': slot, 'stem': s, 'name': t.name, 'w': wins, 'l': losses,
                    'created': s in mk, 'seed': mk[s]['seed'] if s in mk else None})
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True)
    ap.add_argument('--seeds', required=True)
    ap.add_argument('--seasons', type=int, default=2)
    ap.add_argument('--offset', type=int, default=0)
    ap.add_argument('--out', required=True)
    a = ap.parse_args(argv)
    seeds = [int(x) for x in a.seeds.split(',')]
    install = os.path.join(a.work, 'dyn', 'c', 'TONY2')
    os.makedirs(a.out, exist_ok=True)
    os.makedirs(season_sim.LOGS, exist_ok=True)
    xv = start_xvfb(rig.DISPLAY, season_sim.LOGS)
    try:
        g.INSTALL = install                                  # setup_fresh refuses anything but g.INSTALL
        g.setup_fresh(install)
        targets = pick_targets(install, a.offset)
        made = create_all(install, seeds, targets)
        json.dump(made, open(os.path.join(a.out, 'created.json'), 'w'), indent=1)
        print('created', made, flush=True)
        g.launch(install)
        summary = {'install': install, 'created': made, 'seasons': []}
        for n in range(1, a.seasons + 1):
            dr = season_sim.Driver(n, install)
            t0 = time.time()
            try:
                dr.season()
            except season_sim.SimError as e:
                dr.log(f'FAIL {e}')
                summary['error'] = str(e)
                break
            recs = records(install, made)
            json.dump(recs, open(os.path.join(a.out, f'records_s{n}.json'), 'w'), indent=1)
            summary['seasons'].append({'n': n, 'min': round((time.time() - t0) / 60, 1),
                                       'total_w': sum(r['w'] for r in recs), 'teams': len(recs)})
            json.dump(summary, open(os.path.join(a.out, 'summary.json'), 'w'), indent=1)
            if n < a.seasons:
                dr.relaunch()
        return 0 if 'error' not in summary else 1
    finally:
        pf = os.path.join(season_sim.LOGS, 'dosboxx.pid')
        try:
            os.kill(int(open(pf).read()), 9)
        except (OSError, ValueError):
            pass
        if xv:
            xv.kill()


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
