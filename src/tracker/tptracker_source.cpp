// The check data the maps draw and what is known about each check: TPTracker's (proposed) service
// tptracker_api.h when it exports it, else TPTracker's bundled data with the save's seed settings,
// this mod's logic (rando_logic.hpp) and, in an Archipelago game, that mod's tracker service. All
// services are optional imports in mod.cpp and NULL when absent.
#include "check_markers.hpp"
#include "ap_tracker_api.h"
#include "rando_logic.hpp"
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
#include <utility>

namespace dsc::tracker {
namespace {

constexpr const char* kTpTrackerId = "com.mikey022.tp_randomizer_tracker";

TpStageChecks s_data;
std::unordered_map<std::string, std::string> s_labels;
std::vector<TpTemple> s_temples;
bool s_tried = false;
int s_slot = -1;  // the loaded save slot, -1 before one is loaded
// The randomizers whose seeds are read. They keep the same files: the slot's seed hash in the save
// (seed_lookup.hpp) and a log with the seed's settings per hash.
constexpr const char* kRandomizerIds[] = {
    "dev.twilitrealm.randomizer", "com.noahsmaximum.dusklight_archipelago"};

struct SlotSeed {
    std::string mod;   // which randomizer
    std::string hash;  // empty: none found
};

SlotSeed s_seed;  // what s_data and s_logic were set up for
RandoLogic s_logic;
Inventory s_items;
bool s_unsolved = true;  // s_logic has not seen s_items yet

void on_new_save(ModContext*, uint32_t, void*) {
    s_slot = -1;  // the save file still holds the slot's previous game
    s_tried = false;
}

void on_save_loaded(ModContext*, uint32_t slot, void*) {
    s_slot = static_cast<int>(slot);
    s_tried = false;  // the next query rebuilds the data for this slot's seed
}

void on_save_written(ModContext*, uint32_t slot, void*) {
    if (s_seed.hash.empty()) {
        s_slot = static_cast<int>(slot);  // a new game's first save: now its seed is on file
        s_tried = false;
    }
}

// The seed the loaded save slot was started with: from the newest save file that has the slot.
SlotSeed loaded_slot_seed(const std::filesystem::path& dusklightData) {
    namespace fs = std::filesystem;
    std::error_code ec;
    SlotSeed seed;
    if (s_slot < 0) {
        return seed;
    }
    // <Dusklight data>/<region>/Card <X>/<save>.mods/<randomizer id>.json, three levels down:
    // never walk the whole data folder (texture packs, logs, caches).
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
                if (save.path().extension() != ".mods") {
                    continue;
                }
                for (const char* id : kRandomizerIds) {
                    const fs::path file = save.path() / (std::string(id) + ".json");
                    std::string json;
                    if (!read_file(file.string(), json)) {
                        continue;
                    }
                    const std::string name = seed_name_for_slot(json, s_slot);
                    const auto when = fs::last_write_time(file, ec);
                    if (!name.empty() && name.find_first_of("/\\") == std::string::npos &&
                        (seed.hash.empty() || when > newest))
                    {
                        seed = {id, name};
                        newest = when;
                    }
                }
            }
        }
    }
    return seed;
}

bool read_seed_log(const std::filesystem::path& base, const std::string& hash, std::string& text) {
    const std::filesystem::path dir = base / "seeds" / hash;
    return read_file((dir / (hash + " Anti-Spoiler Log.txt")).string(), text) ||
        read_file((dir / (hash + " Spoiler Log.txt")).string(), text);
}

// The settings of that seed, from its log. Falls back to the randomizer's settings.yaml (the last
// seed generated): a new game has no seed in its save file until it is first saved.
SettingsMap loaded_seed_settings(const std::filesystem::path& dusklightData, const SlotSeed& seed) {
    namespace fs = std::filesystem;
    const fs::path data = dusklightData / "mod_data";
    std::string text;
    if (!seed.hash.empty()) {
        bool found = read_seed_log(data / seed.mod, seed.hash, text);
        // The Archipelago mod generates each room's seed in a folder of its own.
        std::error_code ec;
        for (const auto& room : fs::directory_iterator(data / seed.mod / "archipelago", ec)) {
            found = found || read_seed_log(room.path(), seed.hash, text);
        }
        if (found) {
            mods::log::info("seed settings of the loaded slot's seed '{}'", seed.hash);
            return parse_settings_map(text);
        }
    }
    if (seed.mod != kRandomizerIds[1] &&
        read_file((data / kRandomizerIds[0] / "settings.yaml").string(), text))
    {
        mods::log::info("seed settings read from the randomizer's settings.yaml");
        return parse_settings_map(text);
    }
    return {};
}

std::filesystem::path dusklight_data_dir() {
    // Our own data directory is <Dusklight data>/mod_data/<our id>.
    const char* dataDir = nullptr;
    if (svc_host->data_dir(mod_ctx, &dataDir) != MOD_OK || dataDir == nullptr) {
        return {};
    }
    return std::filesystem::path(dataDir).parent_path().parent_path();
}

// TPTracker's bundle: <Dusklight data>/mods/<id>.dusk, or an unpacked <id>/ folder there.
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
    s_temples.clear();
    s_logic = {};
    s_unsolved = true;
    const std::filesystem::path data = dusklight_data_dir();
    if (data.empty()) {
        return;
    }
    const std::filesystem::path mods = data / "mods";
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
    std::string temples;
    if (read_bundle_file(mods, "res/temples.json", temples)) {
        s_temples = parse_temples(temples, s_labels);
    }
    s_seed = loaded_slot_seed(data);
    const SettingsMap settings = loaded_seed_settings(data, s_seed);
    if (s_logic.load(catalogue, settings)) {
        mods::log::info("check logic ready ({} settings)", settings.size());
    } else {
        mods::log::info("no check logic: no randomizer seed, or a TPTracker without its rules");
    }
    // Only the checks the seed randomizes: groups its settings switch off are vanilla.
    const SeedSettings groups = seed_settings_from(settings);
    for (auto& kv : s_data) {
        std::erase_if(kv.second, [](const TpCheck& c) { return (c.cats & CatNeverCheck) != 0; });
        for (TpCheck& c : kv.second) {
            c.inSeed = check_included(c.cats, groups);
        }
    }
    size_t n = 0;
    for (const auto& kv : s_data) {
        n += kv.second.size();
    }
    mods::log::info("TPTracker's check data: {} check places on {} stages", n, s_data.size());
}

// Archipelago's answers by check name, read again when its state version changes: the maps ask
// for every check in every frame. Empty while no Archipelago save is being played.
std::unordered_map<std::string, uint32_t> s_apStates;
uint64_t s_apVersion = 0;
bool s_apRead = false;

bool archipelago_active() {
    if (svc_ap_tracker == nullptr || svc_ap_tracker->header.struct_size < sizeof(ApTrackerService)) {
        return false;
    }
    uint64_t version = 0;
    bool active = false;
    if (svc_ap_tracker->is_active(mod_ctx, &active) != MOD_OK || !active ||
        svc_ap_tracker->state_version(mod_ctx, &version) != MOD_OK)
    {
        s_apRead = false;
        return false;
    }
    if (!s_apRead || version != s_apVersion) {
        s_apRead = true;
        s_apVersion = version;
        s_apStates.clear();
        size_t count = 0;
        if (svc_ap_tracker->check_count(mod_ctx, &count) != MOD_OK) {
            count = 0;
        }
        for (size_t i = 0; i < count; i++) {
            ApCheckInfo info{};
            info.struct_size = sizeof(info);
            if (svc_ap_tracker->check_at(mod_ctx, i, &info) == MOD_OK && info.name != nullptr) {
                s_apStates[info.name] = info.state;
            }
        }
    }
    return !s_apStates.empty();
}

}  // namespace

void observe_loaded_slot() {
    if (svc_save == nullptr ||
        svc_save->observe_saves(mod_ctx, on_new_save, on_save_loaded, on_save_written, nullptr,
            nullptr) != MOD_OK)
    {
        mods::log::info("no save service: the last generated seed's settings are used");
    }
}

bool check_state(const TpCheck& check, bool collected, MarkerState& out) {
    if (s_unsolved && s_logic.loaded() && !s_items.empty()) {
        s_unsolved = false;
        s_logic.solve(s_items);
    }
    const Reach own = s_logic.reach(check.name);
    if (archipelago_active()) {
        const auto it = s_apStates.find(check.name);
        if (it == s_apStates.end()) {
            return false;  // not a location of this room
        }
        // Only the room's own seed settings make this mod's logic comparable.
        out = marker_state_from_ap(
            it->second, s_seed.mod == kRandomizerIds[1] ? own : Reach::Unknown);
        return true;
    }
    if (!check.inSeed) {
        return false;
    }
    out = collected ? MarkerState::Done : marker_state_from_reach(own);
    return true;
}

void set_inventory(Inventory items) {
    if (items != s_items) {
        s_items = std::move(items);
        s_unsolved = true;
    }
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
    const std::filesystem::path data = dusklight_data_dir();
    if (data.empty()) {
        return;
    }
    const std::filesystem::path mods = data / "mods";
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

const std::vector<TpTemple>& tptracker_temples() {
    if (!s_tried) {
        load_data();
    }
    return s_temples;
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
        m.name = c.name;
        out.push_back(m);
    }
    return true;
}

}  // namespace dsc::tracker
