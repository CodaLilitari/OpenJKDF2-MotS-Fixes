# The pilot's workbench

Small scripts for writing a level's plan, and for finding out why a run got stuck.
They read the maps and the unpacked game files that `campaign_pilot.py prepare`
leaves in its work folder. Each says at its top what it takes.

```sh
export OPENJKDF2_PILOT_WORK=~/.cache/openjkdf2-campaign-pilot   # your --work folder, if it's another one
cd tools/campaign-pilot/workbench
python3 brief.py 12escape
```

They need Python 3 with numpy, and matplotlib for the pictures. A room is a sector of
the level file. A place is a point on the map, 0.05 units from the next.

## A new level, step by step

1. **What does the level want?** `brief.py` lists what the scripts tie together. `code.py`
   and `cogc.py` show single scripts, with the numbers of the switches and lifts filled in.
   `items.py` finds the keys, `th.py` says where a thing is and where it moves to.
2. **How far does the map get?** `comps.py` shows the pieces it falls into, `frontier.py`
   the rooms next to what the start reaches, `reach.py` and `stages.py` whether one place
   leads to another.
3. **Where does the way break?** `gap.py` and `near.py` find the closest places on both
   sides, `seam.py` and `wayround.py` the openings between them. `see.py` finds a place to
   shoot from, `water.py` a way up for air.
4. **What does it look like there?** `map.py` draws a floor, `drawmap.py` one with its
   walls. `sec.py`, `quad.py` and `faces.py` give the measures.
5. **Can he make that jump?** `motion.py` tries it in the engine. `hop.py` and `bridge.py`
   look for places where a Force jump helps.
6. **Write the plan**, and play the stretch with `--start` and `--until`
   ([Working on a level](../../../docs/CAMPAIGN_PILOT.md#working-on-a-level)).
7. **Play it many times** with `farm.py`.

## When a run gets stuck

`log.py RUN` says where both players are, and `log.py RUN -t` what led up to it.
`route.py` prints the way that the map knows between two places. If it has none, `prepare LEVEL
--again` with a line in `maps/LEVEL.after` may help. If it has one and nobody gets
through, look at the game itself first: that was how most of the co-op bugs were
found.

`whose.py` lists scripts that remember the local player and then do something to him
when somebody else sets them off. In co-op these are worth reading before anything
goes wrong.

## Everything here

| For | Scripts |
| --- | --- |
| Scripts and things | `brief` `code` `cogc` `showcog` `info` `items` `th` `whose` |
| Rooms and openings | `sec` `adj` `vol` `quad` `chain` `around3` `wayround` `rooms_at` `water` |
| Ways on the map | `route` `rooms` `reach` `stages` `along` `from` `into` `at` `rr` `comps` `frontier` `gap` `near` `near2` `seam` `around` `see` `zones` |
| Jumps and lifts | `links` `links2` `hop` `bridge` `motion` `mv` `bounce` `hops` |
| Models | `faces` `box3do` |
| Pictures | `map` `drawmap` `sheet` |
| Two surveys compared | `nearpt` `cmpdeck` `twoway` |
| Runs | `farm` `log` `names` |
| A guest who cancels and joins again | `cancel_join` |
| Read by the others | `jkl` (level files), `nav` (maps), `where` (folders) |
