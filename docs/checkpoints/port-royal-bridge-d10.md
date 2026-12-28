# Port Royal bridge and Special Preference measurements

CHECKPOINT
role: worker
agent: Codex, owner-directed local Switch release
base: feb42b7
scope: mirrored breakable placements, and comparison of the first water crossing on Port Royal.

The PC event table calls event 91 Special Preference. The run used 1007 forward, knockout, three laps, Hard. The original GameCube run in Dolphin used a Skyline with levels 2,2,3,3,2,3,3,3,3 and aero 2,2. The port ran both the recorded inputs and the same closed-loop driver against its own state. All retail assets were read-only. Lane data and original camera samples are under build/gc-ai-telemetry/career-bot/dec10-port-royal-* in the main workspace. Local probes and raw port results are under out/dec10-portroyal in this worktree.

## Bridge

XO_BRIDGEGATE_1B_00 has eight Smokeable placements. The static mesh of two halves at the lower approach has painted bars above the deck, but the old collision basis put the bars below the deck. A reflected instance cannot be represented by a quaternion. The native PC placement path at 595468 also orthonormalizes its first two rows at 40BD40. This change deliberately preserves the authored visible side when deriving a rigid collision body: absorb reflection and scale into local geometry and centre of mass, retain a proper rotation, and use the same local mapping when rendering the moving prop. There is no track-specific branch or pool size change.

Inputs to the strike probe: retail event, independent world for each target and direction, approach at 28 m/s with the car centred on the visible crossbar. The queue produced an impulse and moved the prop on 12 of 16 approaches before, 16 of 16 after. Both missed halves were hit from both directions after correction. The unmodified event replay registered 9 to 13 bodies during bridge admissions; no placement was discarded. The capacity is 32. Retail regression coverage is in nfsu_race_prop_filter_retail; the focused runtime output is in strike-before.txt and strike-after.txt.

## Water and handling

Original and port selected material 13 at the first puddle. Under a common closed-loop driving policy, both cars lost all four wheel contacts at the lip. Around x=130, their positions were 0.3 m apart; absolute heading-to-horizontal-velocity angles were 23.7 and 26.1 degrees in original and port. Around x=147 the angles were 47.5 and 52.8 degrees. At x=157 the two landing recoveries differed substantially (17.7 and 45.5 degrees), with different incoming states. The fixed-input replay had already diverged before the water; it does not isolate tyre grip. No tyre coefficients changed.

SPARKS (350Z) used selector 3 in both runs by the first puddle. Within a 23 m horizontal radius around the first original Skyline wheel-water sample, maximum rival centre-of-mass height above the same PC course geometry was 0.57 m in Dolphin and 0.45 m in the host port. This reproduces a lift in both. It is not a peak for the entire course. Original screenshots were captured in Dolphin. An additional paired scenery render uses the same original eye and projection; it cannot validate Switch composite lighting or post-processing. The complete docked image remains a hardware check.

## Glass

PC 46A370 calls the impact-sector update at 58D930. Damage reset 58DC10 is called by the state dispatcher at 4241BF and on cinematic return at 42DE3C. The latter is gated by the active camera event and its clear flag. An ordinary frontal wall impact does not request the two-car crash cinematic. No timed fade was added to panel damage.

## Delivery

Default/Release configure, build and retail CTest ran. Both suites retained the same eleven failing baseline tests as the pre-change audit. The Switch NRO and its embedded shaders passed their SDK gates. Local NRO, bridge image and matched camera image are in X:/Games/nfs/updates/342/port-royal-d10. No new Switch runtime check or independent review was completed. The private Gitea service was unavailable during this work.
