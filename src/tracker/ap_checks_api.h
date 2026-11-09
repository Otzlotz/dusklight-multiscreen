#pragma once

/*
 * Proposed service: the Archipelago mod's check status for other mods.
 *
 * The Dusklight Archipelago mod (NoahsMaximum, com.noahsmaximum.dusklight_archipelago) already
 * works out, for every check of the connected slot, whether it is done, in logic or not yet. Its
 * Tracker tab shows that. This service lets another mod read the same answer by check name, so a
 * map (com.otzlotz.dusklight_multiscreen) can mark checks without its own copy of the logic.
 * Positions are not part of it: the check names are the randomizer's own (locations.yaml), the
 * same ones TPTracker's data files use.
 *
 * Status: a PROPOSAL. The Archipelago mod does not export it yet; the companion imports it as
 * optional and shows nothing from it until it does. integrations/archipelago/ has the matching
 * patch. Placed in the public domain (CC0) so it can be copied into the Archipelago mod as is.
 *
 * Rules, as for every Dusklight service: within major version 1, fields and functions are only
 * ever appended; struct_size tells each side what the other knows.
 */

#include <mods/api.h>

#define AP_CHECKS_SERVICE_ID "com.noahsmaximum.dusklight_archipelago.checks"
#define AP_CHECKS_SERVICE_MAJOR 1u
#define AP_CHECKS_SERVICE_MINOR 0u

typedef enum ApCheckStatus {
    AP_CHECK_NOT_YET = 0,    /* not in logic with the items received so far */
    AP_CHECK_IN_LOGIC = 1,   /* in logic, not done */
    AP_CHECK_UNKNOWN = 2,    /* not connected, or the logic has not been built yet */
    AP_CHECK_DONE = 3,       /* collected */
    AP_CHECK_NOT_NEEDED = 4, /* its item belongs to a player who has finished */
} ApCheckStatus;

typedef struct ApChecksService {
    ServiceHeader header;
    /* Bumped whenever any status may have changed, so callers can cache. */
    uint32_t (*revision)(ModContext* ctx);
    /*
     * The status of the check called `name` (the randomizer's check name, e.g. "Wooden Sword
     * Chest") in the connected slot. Game thread only.
     * MOD_OK with *out_status set (AP_CHECK_UNKNOWN while nothing is connected), or
     * MOD_UNAVAILABLE when this slot has no check of that name.
     */
    ModResult (*check_status)(ModContext* ctx, const char* name, uint8_t* out_status);
} ApChecksService;

#ifdef __cplusplus
#include <mods/service.hpp>
#endif

/* Declares svc_ap_checks and, in C++, the ServiceTraits that IMPORT_/EXPORT_SERVICE use. */
MOD_DECLARE_SERVICE(ApChecksService, svc_ap_checks, AP_CHECKS_SERVICE_ID,
    AP_CHECKS_SERVICE_MAJOR, AP_CHECKS_SERVICE_MINOR);
