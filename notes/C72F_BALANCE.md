# C72f balance of created teams (rig, real game)

Driver: tools/m4/rig/balance_run.py. Fresh install per run, 4 created teams (2 per league, the id cap), 12 distinct
seeds over 3 independent rigs, 2 full seasons each (about 7 min of sim per season). create_team.py builds the
teams (CTEAM.EXE is byte-identical by parity). Every team's W and L comes from the V20 headers after the season.

| Group | Team-seasons | Mean W | SD | Min | Max |
|---|---|---|---|---|---|
| Created | 24 | 79.0 | 16.4 | 44 | 106 |
| Stock | 132 | 81.4 | 15.2 | 41 | 110 |

- League mean is 81.0 in all 6 league-seasons (each run sums to 2106 or 2107 wins), so no run was lopsided.
- Created minus stock: -2.4 wins, t = -0.71 (not significant).
- Against the stock 10th and 90th percentile (62, 102): 5 of 24 created team-seasons fall below (2.4 expected), 1 falls
  above (2.4 expected). A small low tilt, 24 samples, not significant.
- Season 1 to season 2 correlation by seed: created 0.73 (n=12), stock 0.58 (n=66). A seed fixes a roster, so a bad
  seed stays bad (seed 5: 49 and 52 wins; seed 10: 60 and 44) and a good one stays good (seed 7: 89 and 106).
- All 6 runs finished 2 seasons with no SimError.

Verdict: created teams are balanced on average and span the stock range (44 to 106 against 41 to 110). The spread
comes from the seed, as it does for a stock roster. The low tail is slightly heavy; 12 seeds cannot settle it. If it
matters, run 30 or more seeds, one season each.
