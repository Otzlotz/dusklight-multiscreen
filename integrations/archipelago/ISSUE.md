# Export the Tracker's check status as a small service

**Title:** Export per-check status (done / in logic / not yet) as a service for other mods

## What

Dusklight Multiscreen (a second-screen map mod, `com.otzlotz.dusklight_multiscreen`, CC0) marks
randomizer checks on its map. For Archipelago it needs the answer your Tracker tab already
computes: for each check of the connected slot, is it **done**, **in logic** or **not yet**.

Today it can only guess from save flags (done or not), because the reachability lives inside the
mod (`ap::tracker::Logic::reachable` / `check_state()`), and copying that logic into another mod
would be a second copy to keep in sync with yours.

## Proposal

A tiny, versioned Dusklight service, `com.noahsmaximum.dusklight_archipelago.checks` v1.0:

```c
uint32_t  revision(ModContext*);                                   // bumps when any status may have changed
ModResult check_status(ModContext*, const char* name, uint8_t* out); // name = the check's name, e.g. "Wooden Sword Chest"
// out: 0 not yet, 1 in logic, 2 unknown (not connected / logic not built), 3 done, 4 not needed
```

- `check_status` returns `MOD_UNAVAILABLE` when the slot has no check of that name; names match
  the ones in `locations.yaml` (657 of 658 TPTracker names match).
- `revision` lets callers cache per frame instead of asking for every check every frame.
- Positions are not part of it; only status by name.
- Nothing changes for players without such a mod. Imports are optional on the other side.

## Ready to apply

The header (CC0, so it can be copied as is) and two patches are in
<https://github.com/Otzlotz/dusklight-multiscreen/tree/desktop-only/integrations/archipelago>
(see its README):

- `checks-service.patch`: v1.8.0 / current main
- `checks-service-1.7.1.patch`: v1.7.1 (no "not needed" state there)

Each adds `src/ap/ap_checks_api.h`, two small functions in `src/ap/mode/tracker.cpp` that reuse
`check_state()`, and the export in `src/mod.cpp`.

**Not built against the full tree** (the generator needs the game headers and
`battery/embed.hpp`); `mod.cpp` was only syntax-checked against the Dusklight SDK headers, so
please treat them as a starting point.

## Questions

1. Are you open to exporting this? Different names or shape are fine, the other side only needs
   status by check name plus a change counter.
2. Is `check_state()` safe to call from the game thread each frame (or only when `revision`
   changes)?
3. Licence: the repositories have no licence file. Is it fine for this API header to be CC0 and
   for the patches to be offered upstream under whatever licence you pick?
