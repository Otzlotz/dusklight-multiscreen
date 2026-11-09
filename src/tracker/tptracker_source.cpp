// Reads TPTracker's checks through its (proposed) service, tptracker_api.h. Imported as optional
// in mod.cpp: until TPTracker exports the service, svc_tptracker stays NULL and this reports
// "not available", so the Item Tracker path is used instead.
#include "check_markers.hpp"
#include "ap_checks_api.h"
#include "tptracker_api.h"
#include "seed_settings.hpp"
#include "tptracker_data.hpp"
#include "tptracker_guide.hpp"
#include "zip_read.hpp"

#include "mods/service.hpp"
#include "mods/svc/host.h"
#include "mods/svc/log.hpp"

#include <climits>
#include <filesystem>
#include <unordered_map>

namespace dsc::tracker {
namespace {

constexpr const char* kTpTrackerId = "com.mikey022.tp_randomizer_tracker";

TpStageChecks s_data;
bool s_tried = false;

// TPTracker's bundle: <Dusklight data>/mods/<id>.dusk, or an unpacked <id>/ folder there. Our own
// data directory is <Dusklight data>/mod_data/<our id>.
bool read_bundle_file(const std::filesystem::path& mods, const char* name, std::string& out) {
    std::string zip;
    if (read_file((mods / (std::string(kTpTrackerId) + ".dusk")).string(), zip) &&
        zip_extract(zip, name, out))
    {
        return true;
    }
    return read_file((mods / kTpTrackerId / name).string(), out);
}

void load_data() {
    s_tried = true;
    const char* dataDir = nullptr;
    if (svc_host->data_dir(mod_ctx, &dataDir) != MOD_OK || dataDir == nullptr) {
        return;
    }
    const std::filesystem::path mods =
        std::filesystem::path(dataDir).parent_path().parent_path() / "mods";
    std::string catalogue;
    std::string positions;
    if (!read_bundle_file(mods, "res/catalogue.json", catalogue) ||
        !read_bundle_file(mods, "res/positions.json", positions))
    {
        mods::log::info("TPTracker's bundle not found in {}; no checks from its data",
            mods.string());
        return;
    }
    if (!parse_tptracker_data(catalogue, positions, s_data)) {
        mods::log::warn("could not read TPTracker's check data");
        return;
    }
    // Only the checks the seed randomizes: groups its settings switch off are vanilla. With the
    // Archipelago mod installed its own answers decide, so only the never-a-check ones go.
    SeedSettings settings;
    if (svc_ap_checks == nullptr) {
        std::string yaml;
        if (read_file((mods.parent_path() / "mod_data" / "dev.twilitrealm.randomizer" /
                          "settings.yaml").string(), yaml))
        {
            settings = parse_seed_settings(yaml);
            mods::log::info("seed settings read from the randomizer's settings.yaml");
        }
    }
    for (auto& kv : s_data) {
        std::erase_if(kv.second, [&](const TpCheck& c) { return !check_included(c.cats, settings); });
    }
    size_t n = 0;
    for (const auto& kv : s_data) {
        n += kv.second.size();
    }
    mods::log::info("TPTracker's check data: {} check places on {} stages", n, s_data.size());
}

// The Archipelago answers, cached until its revision changes: the map asks every frame.
std::unordered_map<std::string, MarkerState> s_apCache;
uint32_t s_apRevision = 0;
bool s_apCacheValid = false;

}  // namespace

bool ap_check_state(const char* name, MarkerState& out) {
    if (svc_ap_checks == nullptr || name == nullptr ||
        svc_ap_checks->header.struct_size < sizeof(ApChecksService))
    {
        return false;
    }
    const uint32_t revision = svc_ap_checks->revision(mod_ctx);
    if (!s_apCacheValid || revision != s_apRevision) {
        s_apCache.clear();
        s_apRevision = revision;
        s_apCacheValid = true;
    }
    const auto hit = s_apCache.find(name);
    if (hit != s_apCache.end()) {
        out = hit->second;
        return true;
    }
    uint8_t status = AP_CHECK_UNKNOWN;
    if (svc_ap_checks->check_status(mod_ctx, name, &status) != MOD_OK) {
        return false;  // not a check of this slot: leave the save's answer
    }
    out = marker_state_from_ap(status);
    s_apCache.emplace(name, out);
    return true;
}

void export_check_guide(const std::filesystem::path& guidesRoot) {
    const std::filesystem::path name = "tptracker-check-guide.html";
    std::error_code ec;
    // Once: the import archives the page, and an archived page is re-converted with the rest.
    if (std::filesystem::exists(guidesRoot / "import" / name, ec) ||
        std::filesystem::exists(guidesRoot / "import" / "done" / name, ec))
    {
        return;
    }
    const char* dataDir = nullptr;
    if (svc_host->data_dir(mod_ctx, &dataDir) != MOD_OK || dataDir == nullptr) {
        return;
    }
    const std::filesystem::path mods =
        std::filesystem::path(dataDir).parent_path().parent_path() / "mods";
    std::string catalogue;
    std::string guides;
    if (!read_bundle_file(mods, "res/catalogue.json", catalogue) ||
        !read_bundle_file(mods, "res/check_guides.json", guides))
    {
        return;  // TPTracker not installed (or an older one without its guide)
    }
    const std::string html = build_check_guide_html(catalogue, guides);
    if (html.empty()) {
        mods::log::warn("could not build the TPTracker check guide");
        return;
    }
    std::filesystem::create_directories(guidesRoot / "import", ec);
    if (FILE* f = fopen((guidesRoot / "import" / name).string().c_str(), "wb")) {
        fwrite(html.data(), 1, html.size(), f);
        fclose(f);
        mods::log::info("TPTracker check guide queued for the guide reader");
    }
}

const std::vector<TpCheck>* tptracker_data_checks(const char* stage) {
    if (!s_tried) {
        load_data();
    }
    if (stage == nullptr) {
        return nullptr;
    }
    const auto it = s_data.find(stage);
    return it == s_data.end() ? nullptr : &it->second;
}

bool tptracker_markers(const char* stage, std::vector<MapMarker>& out) {
    out.clear();
    if (svc_tptracker == nullptr || stage == nullptr ||
        svc_tptracker->header.struct_size < sizeof(TpTrackerChecksService))
    {
        return false;
    }
    uint32_t count = 0;
    if (svc_tptracker->stage_checks(mod_ctx, stage, nullptr, 0, &count) != MOD_OK) {
        return false;
    }
    if (count == 0) {
        return true;  // TPTracker is there and this stage has no checks to mark
    }
    // Reused between frames: the map asks every frame.
    static std::vector<TpTrackerCheck> buf;
    buf.assign(count, TpTrackerCheck{});
    for (TpTrackerCheck& c : buf) {
        c.struct_size = sizeof(TpTrackerCheck);
    }
    uint32_t written = 0;
    if (svc_tptracker->stage_checks(mod_ctx, stage, buf.data(), count, &written) != MOD_OK) {
        return false;
    }
    if (written > count) {
        written = count;
    }
    out.reserve(written);
    for (uint32_t i = 0; i < written; i++) {
        const TpTrackerCheck& c = buf[i];
        MapMarker m;
        m.x = c.map_x;
        m.z = c.map_z;
        m.floor = c.floor == INT32_MIN ? INT_MIN : static_cast<int>(c.floor);
        m.state = marker_state_from_tptracker(c.status);
        out.push_back(m);
    }
    return true;
}

}  // namespace dsc::tracker
