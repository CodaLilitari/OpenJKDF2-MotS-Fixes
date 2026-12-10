# Fractional SDL mouse input

Baseline is Shiny PR 545 at `ea72634b64148c8687d9d651cc5987e7228ce1a4`. Candidate is `8798ff4ea5894e19e6ec034a5119cffecbb98bb2`. Each fixture uses source from the revision supplied at the command line.

- [Axis and binding replay](axis/) compares signed X/Y reports, sensitivity, controller and wheel input, lifecycle resets, and fixed or variable physics. Windows Clang 20 with address and undefined behavior sanitizers yielded 36/70 on the baseline and 70/70 on the candidate. The memory-mapped compatibility configuration passed 6/6 integer checks.
- [First-person camera replay](camera/) drives SDL 3.4.12's real event queue with scripted events and samples the simulated player's orientation and camera matrix. At 600 render fps, 1,000 Hz half-count reports and 150 Hz physics, the same first sweep produced 0° and 62.4999°, respectively, for 62.5° requested. The eight whole-count traces agreed frame for frame. With the candidate, 337 of 449 mid-sweep camera samples repeated in fixed physics and zero repeated in variable physics. These samples describe orientation before GPU presentation.

The historical animation-only replay also yielded identical CSVs from the two revisions across 540 float cases and 540 experimental Q16.16 cases. It supplies yaw directly and retains its documented near-threshold limitations.
