// Companion area map: the companion's own render of the area Link is in, for the MAP page out in
// the field. It draws with the game's minimap renderer (dMap_c), so the look, icons and cursor
// are the game's, but it is a separate instance with its own texture and view:
//
//   - the picture has the map window's shape and pixel size, so the map fills the window and
//     stays sharp at every zoom (the game's minimap is a small square);
//   - it draws every visited room of the stage, not only the one Link is in, wherever the
//     stage's rooms lie side by side, so there is something to pan and zoom out to;
//   - panning it does not move the minimap on the main window.
//
// Registers itself on the frame's copy-2D drawlist like the minimap and the dungeon map
// (multiscreen_dmap.cpp).

#include "dusk/multiscreen.h"
#include "dusk/multiscreen_display.h"
#include "dusk/multiscreen_internal.h"

#include "JSystem/JKernel/JKRExpHeap.h"  // mDoExt heaps are JKRExpHeap*
#include "d/d_com_inf_game.h"
#include "d/d_map.h"
#include "d/d_meter2_info.h"
#include "d/d_meter_map.h"
#include "m_Do/m_Do_ext.h"

#include <cstring>

namespace dusk::companion {
namespace {

namespace mv = dsc::mapview;

// Canvas units per map texel. The game sizes lines and icons in texels: at 2 an icon comes out
// about as large as the dungeon map's (24 units).
constexpr f32 UNITS_PER_TEXEL = 2.0f;
constexpr f32 AREA_FIT = 0.92f;  // part of the window the room's fit fills

class AreaMap : public dMap_c {
public:
    // The constructor's sizes only allocate a buffer the PC build never writes to.
    AreaMap() : dMap_c(16, 16, 16, 16) {}

    // renderingDAmap_c::isDrawRoom still limits this to visited rooms.
    bool isRendAllRoom() const override { return showsWholeStage(); }
    // Texels: the arrow comes out like the dungeon map's (30 units).
    f32 getPlayerCursorSize() override { return 15.0f; }
    f32 getRestartCursorSize() override { return 12.0f; }

    // Display types 2 and 3 are stages whose rooms are only ever shown one at a time; their
    // coordinates may overlap. Type 5 (Hyrule Field) shows one at a time too, but scrolls
    // between them, so they lie side by side.
    bool showsWholeStage() const {
        const int type = renderingAmap_c::getDispType();
        return type != 2 && type != 3;
    }

    // Takes a new picture size. The caller must render in the same frame.
    void resize(const mv::TexSize& size) {
        GXDestroyCopyTex(mImage_p);
        mTexSizeX = size.logicalW;
        mTexSizeY = size.logicalH;
        init(mImage_p, mTexSizeX, mTexSizeY, mTexSizeX, mTexSizeY);
        makeResTIMG(mResTIMG, mTexSizeX, mTexSizeY, mImage_p, (u8*)m_res, 0x33);
    }
};

AreaMap* s_inst;
mv::TexSize s_size{};
char s_areaStage[12];

// The home view: the current room (or stage) fitted to the window. s_mapViewOffX/Z and s_mapZoom
// are relative to it.
bool s_homeValid;
f32 s_homeX;
f32 s_homeZ;

bool createInstance() {
    if (s_inst != NULL) {
        return true;
    }
    // The constructor points the renderers' shared resource at its own copy. That pointer
    // belongs to the game's minimap: put it back.
    dMap_prm_res_s* const shared = dMap_HIO_prm_res_dst_s::m_res;
    JKRHeap* prevHeap = mDoExt_setCurrentHeap(mDoExt_getZeldaHeap());
    s_inst = JKR_NEW AreaMap;
    mDoExt_setCurrentHeap(prevHeap);
    dMap_HIO_prm_res_dst_s::m_res = shared;
    return s_inst != NULL;
}

mv::Bounds roomBounds(dMap_c* map, int room) {
    mv::Bounds b{};
    map->getMapMinMaxXZ(room, &b.minX, &b.minZ, &b.maxX, &b.maxZ);
    return b;
}

}  // namespace

const ResTIMG* areaMapTimg() {
    // isDraw: the picture has been rendered since it was created or resized.
    return s_inst != NULL && s_areaReady && s_inst->isDraw() ? s_inst->mResTIMG : NULL;
}

const mv::TexSize& areaMapSize() {
    return s_size;
}

bool areaMapShowsWholeStage() {
    return s_inst != NULL && s_inst->showsWholeStage();
}

void areaMapUpdate(dMap_c* map) {
    const char* stage = dComIfGp_getStartStageName();
    if (strncmp(stage, s_areaStage, sizeof(s_areaStage) - 1) != 0) {
        strncpy(s_areaStage, stage, sizeof(s_areaStage) - 1);
        s_areaStage[sizeof(s_areaStage) - 1] = '\0';
        s_areaReady = false;
        s_homeValid = false;
        s_mapViewOffX = 0.0f;
        s_mapViewOffZ = 0.0f;
        s_mapZoom = 1.0f;
    }
    // field_0x8d: the minimap has been through its first move, so its room is known.
    const bool haveMap = map != NULL && map->field_0x8d != 0 && map->getStayRoomNo() >= 0 &&
        dComIfGp_getStage()->getStagInfo() != NULL && dMpath_c::isExistMapPathData() &&
        dStage_roomControl_c::getFileList2(map->getStayRoomNo()) != NULL;
    if (!haveMap || !dualscreen::hudOnCompanion()) {
        s_areaReady = false;
        return;
    }
    // Hidden: keep the instance and its last picture. The pause menu's maps need the drawlist's
    // four entries for themselves (see dmapUpdate).
    const int windowStatus = dMeter2Info_getWindowStatus();
    if (s_page.load() != PAGE_MAP || s_mapWorldView || windowStatus == WINDOW_STATUS_FIELD_MAP ||
        windowStatus == WINDOW_STATUS_DUNGEON_MAP)
    {
        return;
    }
    const f32 w = s_mapWindowW;
    const f32 h = s_mapWindowH;
    const mv::TexSize size = mv::tex_size(w, h, h / UNITS_PER_TEXEL, s_pixelScale);
    if (size.pixelW == 0 || !createInstance()) {
        s_areaReady = false;
        return;
    }

    const int room = map->getStayRoomNo();
    const mv::Bounds home = roomBounds(map, room);
    const mv::Bounds stageBounds = s_inst->showsWholeStage()
        ? mv::Bounds{dMpath_c::getMinX(), dMpath_c::getMinZ(), dMpath_c::getMaxX(),
              dMpath_c::getMaxZ()}
        : home;
    const f32 fit = mv::fit_cm_per_px(home, w, h, AREA_FIT);
    if (fit <= 0.0f || !mv::valid(stageBounds)) {
        s_areaReady = false;
        return;
    }
    const f32 homeX = (home.minX + home.maxX) * 0.5f;
    const f32 homeZ = (home.minZ + home.maxZ) * 0.5f;
    const bool moved = s_mapViewOffX != 0.0f || s_mapViewOffZ != 0.0f || s_mapZoom != 1.0f;
    if (!s_homeValid) {
        s_homeValid = true;
        s_homeX = homeX;
        s_homeZ = homeZ;
        s_areaFit = fit;
    } else if (moved && !s_mapResetGlide) {
        const mv::Offset o = mv::rehome({s_mapViewOffX, s_mapViewOffZ, s_mapZoom}, s_homeX,
            s_homeZ, s_areaFit, homeX, homeZ, fit);
        s_mapViewOffX = o.x;
        s_mapViewOffZ = o.z;
        s_mapZoom = o.zoom;
        s_homeX = homeX;
        s_homeZ = homeZ;
        s_areaFit = fit;
    } else {
        // Untouched view: glide over to the room Link walked into.
        s_homeX += (homeX - s_homeX) * ANIM_RATE_GLIDE;
        s_homeZ += (homeZ - s_homeZ) * ANIM_RATE_GLIDE;
        s_areaFit += (fit - s_areaFit) * ANIM_RATE_GLIDE;
    }
    s_areaMinZoom = mv::min_zoom(s_areaFit, mv::fit_cm_per_px(stageBounds, w, h, AREA_FIT));
    if (s_mapZoom < s_areaMinZoom) {
        s_mapZoom = s_areaMinZoom;
    }
    s_mapViewOffX = mv::clamp_offset(s_mapViewOffX, s_homeX, stageBounds.minX, stageBounds.maxX);
    s_mapViewOffZ = mv::clamp_offset(s_mapViewOffZ, s_homeZ, stageBounds.minZ, stageBounds.maxZ);

    const bool resized = !(size == s_size);
    s_size = size;  // before resize(): mapRenderPixels answers from it
    if (resized) {
        invalidateAreaMapPicture();
        s_inst->resize(size);
    }
    // The blinking entries are animated in the game's copy only (renderingAmap_c::draw).
    if (const dMap_prm_res_s* shared = dMap_HIO_prm_res_dst_s::m_res) {
        memcpy(&s_inst->m_res->palette_data[0x2D], &shared->palette_data[0x2D],
            2 * sizeof(shared->palette_data[0]));
    }

    s_areaView = {s_homeX + s_mapViewOffX, s_homeZ + s_mapViewOffZ, s_areaFit / s_mapZoom, w, h};
    s_inst->entry(s_areaView.cx, s_areaView.cz, s_areaView.cmPerPx * h / (f32)size.logicalH, room,
        dMapInfo_c::getNowStayFloorNo());
    s_areaReady = true;
}

}  // namespace dusk::companion
