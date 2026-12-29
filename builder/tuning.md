# Optional console drive-split conversion

For a console trial, pass the uncompressed `Global/GLOBALB.BUN` bytes to
`tuning.normalize(data)`. Use the returned bytes in the trial output only.
The caller decides whether to request PC 1.4 parity. The function performs
no I/O and leaves the input untouched. No existing builder path calls it.

The adapter walks the top-level chunks and requires a single aligned
`0x34600` vehicle table. The complete body, including padding, must match
the verified Xbox, GameCube USA and PS2 USA table. This allows texture
repacking to relocate the table. It does not validate those textures.
Unknown tables, PC inputs, repeated conversion, compressed banks and
malformed chunk streams raise `ValueError`.

Only the drive-split upgrade word at record offset `+0x934` can change.
The stock split stays intact. When the upgrade is active,
`src/vehicle_tuning.cpp` applies this word after gearbox selection.
At the lower boundary the console value fails the strict front-drive
test in `player_front_drive_torque`. The PC value passes that test.
At the upper boundary `ai_powertrain_complete` uses both axles on the
console value and the rear axle on the PC value. The other conditions in
these routines still apply. No engine or physics code changes here.

Run rejection tests with `python -B builder/test_tuning.py`. For the full
comparison, supply one or more genuine unmodified or repacked console banks,
a host probe and an existing local scratch directory.

```text
python -B builder/test_tuning.py --verify <GLOBALB.BUN> --probe <nfsu_probe> --scratch <directory>
```

The native check verifies the original mismatch, the exact allowed word
changes, every record against the PC reference digest and the probe result
after conversion. It needs no PC assets. Whole-file identity checks,
runtime behavior and console compatibility remain outside this check.
