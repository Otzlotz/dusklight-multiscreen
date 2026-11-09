#pragma once

/*
 * Proposed service: TPTracker's randomizer checks for other mods.
 *
 * TPTracker (mikey022, com.mikey022.tp_randomizer_tracker, github.com/mtrevor2/TP_Tracker)
 * already works out, per check, where it is on the game's map and whether it can be reached with
 * the current items and seed settings; it draws that on the pause map and minimap. This service
 * lets another mod read the same answer, so a second screen (dev.siggemckvack.dualscreen_
 * companion) can show it too, without either mod knowing the other's internals.
 *
 * Status: a PROPOSAL. TPTracker does not export it yet; the companion imports it as optional and
 * simply shows nothing from TPTracker until it does. See integrations/tptracker/README.md for a
 * provider sketch. This header is placed in the public domain (CC0) so it can be copied into
 * TPTracker as is.
 *
 * Rules, as for every Dusklight service: within major version 1, fields and functions are only
 * ever appended; struct_size tells each side what the other knows.
 */

#include <mods/api.h>

#define TPTRACKER_CHECKS_SERVICE_ID "com.mikey022.tp_randomizer_tracker.checks"
#define TPTRACKER_CHECKS_SERVICE_MAJOR 1u
#define TPTRACKER_CHECKS_SERVICE_MINOR 0u

typedef enum TpTrackerCheckStatus {
    TPTRACKER_CHECK_INACCESSIBLE = 0, /* not reachable with the current items and settings */
    TPTRACKER_CHECK_ACCESSIBLE = 1,   /* reachable, not collected yet */
    TPTRACKER_CHECK_UNKNOWN = 2,      /* the logic cannot tell (e.g. no seed loaded) */
    TPTRACKER_CHECK_OBTAINED = 3,     /* collected (or marked done by the player) */
} TpTrackerCheckStatus;

typedef struct TpTrackerCheck {
    uint32_t struct_size;
    /* The check's name as TPTracker shows it. Valid until the next stage_checks call. */
    const char* name;
    /* Position in the game MAP's coordinates: the same x/z TPTracker's own map markers are drawn
     * at (room offsets already applied, as dMapInfo_n::correctionOriginPos does). */
    float map_x;
    float map_z;
    /* The map floor the marker belongs to (the game's dMpath floor number), or INT32_MIN when the
     * check has no floor (overworld). */
    int32_t floor;
    /* TpTrackerCheckStatus. */
    uint8_t status;
    uint8_t reserved[3];
} TpTrackerCheck;

typedef struct TpTrackerChecksService {
    ServiceHeader header;
    /* Bumped whenever any status or position may have changed, so callers can cache. */
    uint32_t (*revision)(ModContext* ctx);
    /*
     * The checks TPTracker would mark on the map of `stage` (e.g. "D_MN05"), after its own
     * filters (hint signs, hidden categories) but INCLUDING obtained ones, so callers can choose.
     * Writes up to `capacity` entries to `out` (each with struct_size set by TPTracker) and the
     * total available to *out_count. Call with capacity 0 to ask for the count. Game thread only.
     * MOD_OK, or MOD_UNAVAILABLE when no seed/save is loaded.
     */
    ModResult (*stage_checks)(ModContext* ctx, const char* stage, TpTrackerCheck* out,
        uint32_t capacity, uint32_t* out_count);
} TpTrackerChecksService;

#ifdef __cplusplus
#include <mods/service.hpp>
#endif

/* Declares svc_tptracker and, in C++, the ServiceTraits that IMPORT_/EXPORT_SERVICE use. */
MOD_DECLARE_SERVICE(TpTrackerChecksService, svc_tptracker, TPTRACKER_CHECKS_SERVICE_ID,
    TPTRACKER_CHECKS_SERVICE_MAJOR, TPTRACKER_CHECKS_SERVICE_MINOR);
