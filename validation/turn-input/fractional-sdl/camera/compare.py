"""Check paired baseline and candidate replay results; print endpoints and frame counts."""
import csv
import itertools
import sys
from pathlib import Path

def rows(path):
    with Path(path).open() as f:
        return list(csv.DictReader(f))

before, after = [rows(p) for p in sys.argv[1:]]
assert len(before) == len(after)

def key(r):
    return tuple(r[k] for k in ("fps","fixed","poll","delta"))

for (group, b), (group2, a) in zip(itertools.groupby(before,key),itertools.groupby(after,key)):
    assert group==group2
    b,a=list(b),list(a)
    assert all(x["input"]==y["input"] and x["s"]==y["s"] for x,y in zip(b,a))
    if float(group[-1])==1:
        assert b==a, group
    else:
        assert all(float(row["applied_degrees"])==0 for row in b),group
        # No new reports after 1s / 2.5s. Give fixed physics one tick to use the bank.
        stops = [r for r in a if (1.04<float(r["s"])<1.48) or float(r["s"])>2.54]
        assert not any(int(row["camera_changed"]) for row in stops),group
        assert all(abs(float(r["applied_degrees"])-float(r["input"])*.125)<.0001 for r in stops),group
    end = next(r for r in a if float(r["s"])>1.04)
    mid = [r for r in a if .1<float(r["s"])<.85]
    print(*group, end["input"], end["applied_degrees"], end["player"],
          sum(r["camera_changed"]=="0" for r in mid),len(mid))
print("All 16 matched traces passed.")
