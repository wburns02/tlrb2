#!/usr/bin/env python3
"""Build CREATE TEAM (C72b, create_team.c): the host binary create_team_host with gcc (always rebuilt),
and the DOS program CTEAM.EXE with OpenWatcom (wcl386, 32-bit with the DOS/32A extender bound in, as
build_rosters.py does). WATCOM is /mnt/nvme/tools/openwatcom.

usage: build_create_team.py [--host-only | --dos-only]
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = 'create_team.c'
HOST = os.path.join(HERE, 'create_team_host')
EXE = os.path.join(HERE, 'CTEAM.EXE')
WATCOM = '/mnt/nvme/tools/openwatcom'

HOST_CMD = ['gcc', '-std=c99', '-O1', '-Wall', '-Wextra', '-Werror',
            '-o', 'create_team_host', SRC]
DOS_CMD = ['wcl386', '-q', '-bt=dos', '-l=dos32a', '-os', '-wx', '-we',
           '-k65536', SRC, '-fe=CTEAM.EXE']


def build_host():
    subprocess.run(HOST_CMD, check=True, cwd=HERE)
    return HOST


def build_dos():
    if not os.path.isdir(WATCOM):
        return None
    env = dict(os.environ)
    env['WATCOM'] = WATCOM
    # binw holds dos32a.exe, the stub wlink binds in
    env['PATH'] = (os.path.join(WATCOM, 'binl64') + os.pathsep
                   + os.path.join(WATCOM, 'binw') + os.pathsep + env.get('PATH', ''))
    env['INCLUDE'] = os.path.join(WATCOM, 'h')
    r = subprocess.run(DOS_CMD, cwd=HERE, env=env)
    for leftover in ('create_team.o', 'create_team.obj', 'create_team.err'):
        p = os.path.join(HERE, leftover)
        if os.path.exists(p):
            os.remove(p)
    if r.returncode != 0:
        raise SystemExit('wcl386 failed')
    return EXE


def main(argv):
    host_only = '--host-only' in argv
    dos_only = '--dos-only' in argv
    if host_only and dos_only:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    if not dos_only:
        build_host()
    if not host_only:
        if build_dos() is None:
            if dos_only:
                raise SystemExit('OpenWatcom not found at ' + WATCOM)
            print('OpenWatcom not found at %s: CTEAM.EXE not built' % WATCOM)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
