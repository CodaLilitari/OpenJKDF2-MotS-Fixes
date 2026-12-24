# Campaign pilot

Two co-op engines on one machine, each playing its own character through the
single-player campaign with keyboard and mouse events only.
[docs/CAMPAIGN_PILOT.md](../../docs/CAMPAIGN_PILOT.md) says how to run it, what
it proves and how the plans are written.

- `campaign_pilot.py`: `prepare`, `play`, `campaign`, `check`
- `jk_levels.py`, `level_rules.py`: read levels and scripts from the game's files
- `plans/`: what to do in each level
- `maps/`: notes for the survey. The maps themselves are made on your machine.
- `workbench/`: scripts for writing plans and for finding out why a run got stuck
- `results/`: what the unbroken runs from the first level to the credits say of themselves
- `HANDOFF.md`: how to go on from here
