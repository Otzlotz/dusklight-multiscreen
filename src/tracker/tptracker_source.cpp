// Reads TPTracker's checks through its (proposed) service, tptracker_api.h. Imported as optional
// in mod.cpp: until TPTracker exports the service, svc_tptracker stays NULL and this reports
// "not available", so the Item Tracker path is used instead.
#include "check_markers.hpp"
#include "ap_checks_api.h"
#include "tptracker_api.h"
#include "seed_lookup.hpp"
#include "seed_settings.hpp"
#include "tptracker_data.hpp"
#include "tptracker_guide.hpp"
#include "zip_read.hpp"

#include "mods/service.hpp"
#include "mods/svc/host.h"
#include "mods/svc/log.hpp"
#include "mods/svc/save.h"

#include <climits>
#include <filesystem>
#include <unordered_map>

namespace dsc::tracker {
namespace {

constexpr const char* kTpTrackerId = "com.mikey022.tp_randomizer_tracker";

TpStageChecks s_data;
std::unordered_map<std::string, std::string> s_labels;
bool s_tried = false;
int s_slot = -1;  // the loaded save slot, -1 before one is loaded

// The settings of the seed the loaded save slot uses: its slot's seed name from the randomizer's
// save file (the newest one that has the slot), then that seed's Anti-Spoiler Log header. Falls
// back to the randomizer's settings.yaml (the last seed generated) when any step is missing.
SeedSettings loaded_seed_settings(const std::filesystem::path& dusklightData) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string seed;
    if (s_slot >= 0) {
        // <Dusklight data>/<region>/Card <X>/<save>.mods/dev.twilitrealm.randomizer.json, three
        // levels down: never walk the whole data folder (texture packs, logs, caches).
        fs::file_time_type newest{};
        for (const auto& region : fs::directory_iterator(dusklightData, ec)) {
            if (!region.is_directory(ec)) {
                continue;
            }
            for (const auto& card : fs::directory_iterator(region.path(), ec)) {
                if (card.path().filename().string().rfind("Card", 0) != 0) {
                    continue;
                }
                for (const auto& save : fs::directory_iterator(card.path(), ec)) {
                    const fs::path file = save.path() / "dev.twilitrealm.randomizer.json";
                    std::string json;
                    if (save.path().extension() != ".mods" ||
                        !read_file(file.string(), json))
                    {
                        continue;
                    }
                    const std::string name = seed_name_for_slot(json, s_slot);
                    const auto when = fs::last_write_time(file, ec);
                    if (!name.empty() && (seed.empty() || when > newest)) {
                        seed = name;
                        newest = when;
                    }
                }
            }
        }
    }
    const fs::path rand = dusklightData / "mod_data" / "dev.twilitrealm.randomizer";
    std::string text;
    if (!seed.empty() && seed.find_first_of("/\\") == std::string::npos &&
        (read_file((rand / "seeds" / seed / (seed + " Anti-Spoiler Log.txt")).string(), text) ||
            read_file((rand / "seeds" / seed / (seed + " Spoiler Log.txt")).string(), text)))
    {
        mods::log::info("seed settings of the loaded slot's seed '{}'", seed);
        return parse_seed_settings(text);
    }
    if (read_file((rand / "settings.yaml").string(), text)) {
        mods::log::info("seed settings read from the randomizer's settings.yaml");
        return parse_seed_settings(text);
    }
    return {};
}

void on_save_loaded(ModContext*, uint32_t slot, void*) {
    s_slot = static_cast<int>(slot);
    s_tried = false;  // the next query rebuilds the data for this slot's seed
}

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
    s_data.clear();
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
    if (!parse_tptracker_data(catalogue, positions, s_data, &s_labels)) {
        mods::log::warn("could not read TPTracker's check data");
        return;
    }
    // Only the checks the seed randomizes: groups its settings switch off are vanilla. With the
    // Archipelago mod installed its own answers decide, so only the never-a-check ones go.
    SeedSettings settings;
    if (svc_ap_checks == nullptr) {
        settings = loaded_seed_settings(mods.parent_path());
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

void observe_loaded_slot() {
    if (svc_save == nullptr ||
        svc_save->observe_saves(mod_ctx, nullptr, on_save_loaded, nullptr, nullptr, nullptr) !=
            MOD_OK)
    {
        mods::log::info("no save service: the last generated seed's settings are used");
    }
}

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
        mods::log::info("TPTracker's check guide not found in {}", mods.string());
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

const char* tptracker_stage_label(const char* stage) {
    if (!s_tried) {
        load_data();
    }
    const auto it = stage == nullptr ? s_labels.end() : s_labels.find(stage);
    return it == s_labels.end() ? stage : it->second.c_str();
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
