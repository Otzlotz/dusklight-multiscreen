#pragma once

/*
 * The tracker service of the Dusklight Archipelago mod (NoahsMaximum,
 * com.noahsmaximum.dusklight_archipelago, exported since v1.9): every check of the connected room
 * and whether it is done, in logic, not yet, or not needed. The answers come from the room's own
 * seed, so the companion needs no logic of its own for them.
 *
 * This declares the binary interface that mod publishes in
 * include/dusklight_archipelago/tracker.h; field order and values must stay as they are there.
 * Imported as optional. Game thread only.
 */

#include <mods/api.h>

#ifdef __cplusplus
#include <mods/service.hpp>
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AP_TRACKER_SERVICE_ID "com.noahsmaximum.dusklight_archipelago.tracker"
#define AP_TRACKER_SERVICE_MAJOR 1u
#define AP_TRACKER_SERVICE_MINOR 0u

typedef enum ApCheckState {
    AP_CHECK_UNKNOWN = 0,    /* logic not ready */
    AP_CHECK_NOT_YET = 1,    /* not in logic with what the player has */
    AP_CHECK_IN_LOGIC = 2,   /* in logic now */
    AP_CHECK_DONE = 3,       /* collected */
    AP_CHECK_NOT_NEEDED = 4, /* open, but its item's owner has finished */
} ApCheckState;

typedef struct ApCheckInfo {
    uint32_t struct_size; /* set by the caller */
    const char* name;     /* Archipelago location name; valid until state_version changes */
    const char* region;
    uint32_t state; /* ApCheckState */
} ApCheckInfo;

typedef struct ApTrackerService {
    ServiceHeader header;
    /* Changes whenever any answer below may have changed. */
    ModResult (*state_version)(ModContext* ctx, uint64_t* out_version);
    /* Whether an Archipelago save is being played with its room's checks known. */
    ModResult (*is_active)(ModContext* ctx, bool* out_active);
    ModResult (*check_count)(ModContext* ctx, size_t* out_count);
    ModResult (*check_at)(ModContext* ctx, size_t index, ApCheckInfo* out_info);
    /* MOD_INVALID_ARGUMENT when the room has no check of that name. */
    ModResult (*check_state)(ModContext* ctx, const char* name, uint32_t* out_state);
} ApTrackerService;

MOD_DECLARE_SERVICE(ApTrackerService, svc_ap_tracker, AP_TRACKER_SERVICE_ID,
    AP_TRACKER_SERVICE_MAJOR, AP_TRACKER_SERVICE_MINOR);
