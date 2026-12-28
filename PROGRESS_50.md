# Development log | ports-50

The source and Windows builder are published together. Use the
[builder instructions](builder/README.md) to create a local installation.
The ports use supplied game data. This round did not change engine
heat accumulation, damage thresholds or the overheat rule.

## Nintendo Switch

This snapshot follows the earlier tournament build. The existing career,
Quick Race, tuning and split-screen systems remain available. The build
target produces the normal application with the forwarder filename.

- Changing speed units preserves stored road options while a temporary
  display override is active.
- Normal races avoid allocating and encoding a replay state on every
  simulation step. Recording and explicit verification still have a
  state stream. Release labels cannot silently switch on diagnostics.
- The boost gauge inserts only the required geometry. The HUD no longer
  constructs gauge elements that will be discarded. Collision sound
  state is cleared in place and an unchanged pause state avoids repeated
  writes to the audio thread.
- Campaign sweep logs reject malformed numeric fields. Vehicle test
  failures with missing telemetry now report the original failure.
- Audio tests separate a live horn and pause from the finish fade, when
  a new horn must be suppressed.

## Verification

At 2fc4e96d, Windows host tests with the PC data covered 434 default
and 437 Release cases including the retail fixtures. Individual reruns
were needed after timeouts and a slow-decoder test failure under load.
The final affected tests passed with unchanged limits. The Switch SDK
suite passed 65/65. The package checks cover gameplay flags, shaders
and the exact SD entry.

At 2fc4e96d, host control replays for career events 70 and 98 matched
the earlier version across 3,708 steps. At event 98 the sum of requested
allocation sizes inside RaceRun::commit fell from 73,073,744 to 2,720
bytes over that run. This measures cumulative allocation requests on the PC.
Peak resident memory and time saved on a Switch remain unmeasured.

## Building from your PC copies

At 4cc1a2da, the Windows builder tests covered input selection, ambiguous
archives, a console disc, invalid executables and keeping useful conversion
reports after a failure. The same code ships in all three repositories.
Use the test script in builder/ to rerun these checks.

The donor path was exercised with a directory and PC archives. For ISO
coverage, a local test image containing the required installed PC files
was read through 7-Zip. That test does not cover original installer CDs.
The selected Underground files include the loading sprites in GLOBALA.BUN.
An earlier allow-list omitted this bank and the Vita smoke test caught
a failure between the opening movies and title. The current builder
checks the bank before staging the SD tree.

## Independent checks

At 1b1ee342, the snapshot matched the independently reviewed runtime and
tests at 6a435bc1. A repeated run of the previous Windows race session
test exposed an intermittent stack overflow. The test now allocates its
large session fixtures on the heap. The stack limit, game code and
test assertions stayed the same. The corrected executable passed 105
successive starts per configuration.

At 6a435bc1, the desktop runs covered 434/434 default and 437/437
Release checks with the PC fixtures enabled. These are totals across
the main runs and targeted reruns after timeouts under load. The
independent Switch SDK checks passed 65/65 at 2fc4e96d with the same
gameplay sources. They do not measure input latency or hardware FPS.

## What remains to check

No new physical console run was made for this snapshot. There is no
measured FPS improvement claimed here. Recheck saves with a backup,
input response, a complete race and a return to the garage on the target
before relying on a new installation for an extended playthrough.
