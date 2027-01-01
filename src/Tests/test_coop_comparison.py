#!/usr/bin/env python3
"""Check the co-op comparison rules without loading a game or any assets."""

import unittest

from run_coop_world_e2e_test import compare


class Seat:
    def __init__(self, frames, wall="", room=""):
        self.frames = iter(frames)
        self.wall = wall
        self.room = room

    def ask(self, what):
        if what == "things":
            # A single dropped item, with the indicated light value, or none.
            light = next(self.frames)
            if light == "-":
                return []
            return [f"98\t5\t67648\t+rifle\t1 2 3\t1\t0\t77\t{light}\t-\t-\t1\t1\t1\t0\t0\t0\t-1"]
        if what == "walls" and self.wall:
            return [self.wall]
        if what == "rooms" and self.room:
            return [self.room]
        return []


class Comparison(unittest.TestCase):
    def test_drop_between_reads(self):
        # Four samples and a follow-up only for a brand-new, one-sided drop.
        for host, guest, mismatch in [
            ("---11", "----1", False),   # delivered on the next tick
            ("----1", "---11", False),
            ("---1-", "-----", False),   # gone from both
            ("---11", "-----", True),    # one side never gets it
            ("-----", "---11", True),
            ("---11", "----0", True),    # present now but different
            ("--11", "----", True),      # already missing twice
            ("1111", "----", True),
            ("1111", "1111", False),
        ]:
            with self.subTest(host=host, guest=guest):
                _, errors = compare(Seat(host), Seat(guest), looks=4, gap=0)
                self.assertEqual(bool(errors), mismatch, errors)

    def test_camera_indicator_only(self):
        wall = "16\t0\t4\t3\t{}\t0.00\tswitch.mat\t444"
        local = wall + "\tviewswitch"
        for other, mismatch in [
            (local.format(1), False),
            (local.format(2), True),
            (wall.format(1), True),
            (local.format(1).replace("444", "445"), True),
            (local.format(1).replace("switch.mat", "door.mat"), True),
            (local.format(1).replace("0.00", "0.80"), True),
        ]:
            with self.subTest(other=other):
                _, errors = compare(Seat("----", local.format(0)), Seat("----", other), looks=4, gap=0)
                self.assertEqual(bool(errors), mismatch, errors)
        _, errors = compare(Seat("----", wall.format(0)), Seat("----", wall.format(1)), looks=4, gap=0)
        self.assertTrue(errors)


if __name__ == "__main__":
    unittest.main()
