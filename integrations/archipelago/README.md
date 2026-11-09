# Proposal: a checks service in the Dusklight Archipelago mod

**For:** [Dusklight-Archipelago](https://github.com/noahsmaximum/Dusklight-Archipelago)
(`com.noahsmaximum.dusklight_archipelago`, tested against v1.6.0).
**From:** Dusklight Multiscreen, which marks randomizer checks on its second-screen map.

The Archipelago mod's Tracker tab already knows, per check, whether it is done, in logic or not
yet, using the seed's own logic. This patch exports that answer as a small versioned service,
`com.noahsmaximum.dusklight_archipelago.checks`, so another mod can read it by check name instead
of copying the logic. Nothing changes for players without such a mod.

- `checks-service.patch` (v1.8.0 and current main) and `checks-service-1.7.1.patch` (no "not needed" state there): `git apply` one to the Archipelago repository. Neither fits 1.6.0, whose tracker code is laid out differently. It adds
  `src/ap/ap_checks_api.h` (CC0, same as `src/tracker/ap_checks_api.h` here), two small functions
  in `src/ap/mode/tracker.cpp` that reuse `check_state()`, and the export in `src/mod.cpp`.
  Not built against the full Archipelago tree here (its generator needs the game headers and
  `battery/embed.hpp`); `src/mod.cpp` was syntax-checked with the Dusklight SDK headers.
- Companion side: imports the service as **optional** (`src/mod.cpp`, `tptracker_source.cpp`).
  When the Archipelago mod is installed and exports it, the map takes reachable / not yet / done
  from it for the checks it draws from TPTracker's data; without it the map uses the save's flags.
