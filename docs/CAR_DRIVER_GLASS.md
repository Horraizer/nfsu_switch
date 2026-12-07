# Native car driver binding and glass coverage

The PC CarRenderInfo constructor at 0x0056A130 installs the default driver
texture replacement without a front-end/world condition. It initializes
the source slot to DRIVER (0x5799E60B), then the block
0x0056A8FA..0x0056A919 sets the destination to DRIVER_MALE (0xA244D489).
Changing the destination invalidates the cached texture pointer. An
already matching destination retains its cache. These are constructor
observations, not a claim about a later explicit driver override.

The reference executable is PC Underground 1.4 USA speed.exe, SHA-256
C0FAD450912952F53809A54690D235AA8B4E25B9F46650693C7CBEE1B4C074B7.
The destination texture's authored alpha test is decoded by the same
texture-info rules documented in MATERIALS.md.

The former port applied this replacement only to front-end cars. In the
race Eclipse, a transparent DRIVER card can intersect the side glass.
The placeholder writes depth even where its output alpha is zero. Later
tinted WINDSHIELD fragments fail depth, exposing a triangular interior
patch. The fix applies the same constructor replacement to the common
preparation path. The actual DRIVER_MALE cutout state rejects the card's
transparent fragments. It changes no tint coefficients, window geometry,
shader equation, decal state or late-glass ordering.

The desktop viewer loads its stock-car geometry separately. Both entry
points use alias_stock_driver_textures before resolving texture inputs.
The viewer's raw mesh/skin-only path retains its explicit source inputs.

The stock, tuned, selection, viewer, draw-command detail and particle-frame
tests pin the resulting CPU frames. Replacing only the native driver with
the source placeholder reproduces each changed parent frame exactly.
The real command snapshot changes only that texture and its native state;
body paint, placement and all other commands stay identical. The smoke
witness retains its signed particle contribution and controller state.

The real-asset nfsu_car_glass_order_retail test covers the world binding
and its authored cutout state, Eclipse source LODs, and the existing Acura
window/decal/rival ordering controls. Source geometry and retail texture
files remain read-only. No car-specific triangle or tint-level exception
is needed.
