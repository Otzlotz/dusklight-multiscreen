#include "config.hpp"
#include "hooks.hpp"
#include "slots.hpp"
#include "present.hpp"
#include "tracker/ap_checks_api.h"
#include "tracker/check_markers.hpp"
#include "tracker/tptracker_api.h"
#include "tracker/tracker_client.hpp"
#include "desktop_window.hpp"

#include "dusk/multiscreen.h"
#include "dusk/multiscreen_display.h"
#include "dusk/game_access.h"
#include "dusk/guide/store.hpp"
#include "dusk/main.h"
#include "dusk/settings.h"
#include "dusk/version.hpp"
#include "aurora/lib/device.hpp"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/gfx.h"
#include "mods/svc/hook.h"
#include "mods/svc/host.h"
#include "mods/svc/log.hpp"
#include "mods/svc/save.h"
#include "mods/svc/ui.h"
#include "mods/svc/window.h"
#include "mods/svc/net.h"

#include "d/d_com_inf_game.h"
#include "d/d_meter2_info.h"
#include "d/d_save.h"
#include "dolphin/dvd.h"

#include <cstring>
#include <filesystem>

DEFINE_MOD();
IMPORT_SERVICE(LogService, svc_log);
IMPORT_SERVICE(HostService, svc_host);
IMPORT_SERVICE(HookService, svc_hook);
IMPORT_SERVICE(GfxService, svc_gfx);
IMPORT_SERVICE(ConfigService, svc_config);
IMPORT_SERVICE(UiService, svc_ui);
IMPORT_SERVICE(WindowService, svc_window);
// Optional: only the randomizer tracker integration talks to the network (src/tracker).
IMPORT_OPTIONAL_SERVICE(NetService, svc_net);
// Optional: TPTracker's checks with reachability, once it exports this (proposed) service.
IMPORT_OPTIONAL_SERVICE(TpTrackerChecksService, svc_tptracker);
// Optional: the Archipelago mod's check status (in logic / not yet / done), once it exports this
// (proposed) service. Only when that mod is installed.
IMPORT_OPTIONAL_SERVICE(ApChecksService, svc_ap_checks);
// Which slot is loaded, so the maps follow that save's randomizer seed (tptracker_source.cpp).
IMPORT_OPTIONAL_SERVICE(SaveService, svc_save);

// ---- shims the ported companion code links against ----

namespace dusk {
bool IsGameLaunched = false;

Settings& getSettings() {
    static Settings s;
    return s;
}

namespace version {
bool isRegionPal() {
    const DVDDiskID* id = DVDGetCurrentDiskID();
    return id != nullptr && id->gameName[3] == 'P';
}
}  // namespace version
}  // namespace dusk

namespace aurora::device {
// The fork's haptics are the device vibrator (aurora opens SDL's VIBRATOR_SERVICE haptic), not
// the controller motor; same strength mix as aurora, routed through the Java side.
void rumble(uint16_t lowFreq, uint16_t highFreq, uint16_t durationMs) noexcept {
    // Desktop: no device vibrator, and a click on another monitor should not rumble the pad.
    (void)lowFreq;
    (void)highFreq;
    (void)durationMs;
}
}  // namespace aurora::device

namespace {


GfxStageHookHandle g_beforeHudHook = 0;
GfxStageHookHandle g_afterHudHook = 0;

void on_frame_before_hud(ModContext*, const GfxStageContext*, void*) {
    dusk::dualscreen::beginHudCapture();
}

void on_frame_after_hud(ModContext*, const GfxStageContext*, void*) {
    dusk::dualscreen::endHudCapture();
}

void pump_input() {
    dsc::desktop::TouchEvent events[64];
    const size_t n = dsc::desktop::drain_touch(events, 64);
    for (size_t i = 0; i < n; ++i) {
        if (events[i].action == dsc::desktop::kWheel) {
            dusk::companion::wheelEvent(events[i].u, events[i].v, events[i].notches);
        } else if (events[i].action == dsc::desktop::kPinch) {
            dusk::companion::pinchZoom(events[i].notches, events[i].u, events[i].v);
        } else {
            dusk::companion::touchEvent(events[i].action, events[i].u, events[i].v);
        }
    }
    dusk::companion::setBatteryStatus(-1, false);  // desktops: unknown, the HUD hides it
}

// The fork's duskExecute() additions: requests the touch layer queued during the draw pass are
// consumed here, on the game thread, in the frame loop.
void run_companion_frame() {
    // The game only refreshes the play-side mirror of select items 0/1 (dMeter2_c::_create
    // loops i < 2), so after a save is loaded the slot buttons' entries hold stale raw values and
    // the companion draws the wrong icon for them. Resolve them from the save every frame; the
    // setter is trivial and idempotent.
    for (int i = SELECT_ITEM_DOWN; i < MAX_SELECT_ITEM; i++) {
        dComIfGp_setSelectItem(i);
    }

    dusk::companion::beginFrameCompanionInput();
    dsc::slots::update();

    if (dusk::companion::consumeTransformRequest()) {
        // No dynamic_cast: RTTI does not reliably match across the mod/game boundary.
        if (daAlink_c* link = daAlink_getAlinkActorClass()) {
            ga::cast(link)->tryQuickTransform();
        } else {
            mods::log::warn("transform requested but no Link actor");
        }
    }
    if (dusk::companion::consumeWarpRequest()) {
        constexpr u8 MAP_STATUS_FIELD_MAP_WARP = 3;
        dMeter2Info_setMapStatus(MAP_STATUS_FIELD_MAP_WARP);
    }
    dusk::companion::flushQueuedSounds();
}

}  // namespace

extern "C" {

MOD_EXPORT ModResult mod_initialize(ModError* error) {
    GfxStageHookDesc before = GFX_STAGE_HOOK_DESC_INIT;
    before.callback = on_frame_before_hud;
    GfxStageHookDesc after = GFX_STAGE_HOOK_DESC_INIT;
    after.callback = on_frame_after_hud;
    if (svc_gfx->register_stage_hook(
            mod_ctx, GFX_STAGE_FRAME_BEFORE_HUD, &before, &g_beforeHudHook) != MOD_OK ||
        svc_gfx->register_stage_hook(
            mod_ctx, GFX_STAGE_FRAME_AFTER_HUD, &after, &g_afterHudHook) != MOD_OK)
    {
        return mods::set_error(error, MOD_ERROR, "failed to register frame hooks");
    }
    if (!dsc::desktop::init()) {
        return mods::set_error(error, MOD_ERROR, "failed to set up the second-screen window");
    }
    if (!dsc::hooks::install()) {
        return mods::set_error(error, MOD_ERROR, "failed to install game hooks");
    }
    if (!dsc::config::init()) {
        return mods::set_error(error, MOD_ERROR, "failed to set up configuration");
    }
    const char* dataDir = nullptr;
    if (svc_host->data_dir(mod_ctx, &dataDir) == MOD_OK && dataDir != nullptr) {
        dusk::guide::set_guides_root(std::filesystem::path(dataDir) / "guides");
        if (!dusk::guide::ensure_dirs()) {
            mods::log::warn("could not create the guide store under {}", dataDir);
        } else if (dusk::getSettings().game.guideEnabled.getValue()) {
            dsc::tracker::export_check_guide(dusk::guide::guides_root());
        }
    } else {
        mods::log::warn("no data directory; the guide reader is unavailable");
    }
    dsc::tracker::observe_loaded_slot();
    return MOD_OK;
}

MOD_EXPORT ModResult mod_update(ModError*) {
    dusk::IsGameLaunched = true;  // mod_update only runs from the game's frame loop
    dsc::desktop::update();
    dsc::present::update();
    dsc::tracker::update();
    pump_input();
    run_companion_frame();
    return MOD_OK;
}

MOD_EXPORT ModResult mod_shutdown(ModError*) {
    if (g_beforeHudHook != 0) {
        svc_gfx->unregister_stage_hook(mod_ctx, g_beforeHudHook);
        g_beforeHudHook = 0;
    }
    if (g_afterHudHook != 0) {
        svc_gfx->unregister_stage_hook(mod_ctx, g_afterHudHook);
        g_afterHudHook = 0;
    }
    dsc::slots::shutdown();
    dsc::hooks::shutdown();
    dsc::tracker::shutdown();
    // Drop the swapchain before the Presentation goes away (see ack_surface_change).
    dsc::present::shutdown();
    dusk::dualscreen::shutdown();
    dsc::desktop::shutdown();
    return MOD_OK;
}
}
