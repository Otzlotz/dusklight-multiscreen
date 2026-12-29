#include "tptracker_data.hpp"

#include "seed_settings.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

namespace dsc::tracker {
namespace {

using nlohmann::json;

bool read_pos(const json& j, float out[3]) {
    if (!j.is_array() || j.size() != 3) {
        return false;
    }
    for (size_t i = 0; i < 3; i++) {
        if (!j[i].is_number()) {
            return false;
        }
        out[i] = j[i].get<float>();
    }
    return true;
}

FlagKind kind_from(const std::string& s) {
    if (s == "chest") {
        return FlagKind::Chest;
    }
    if (s == "item") {
        return FlagKind::Item;
    }
    if (s == "switch") {
        return FlagKind::Switch;
    }
    if (s == "event") {
        return FlagKind::Event;
    }
    return FlagKind::None;
}

std::string without_apostrophes(std::string s) {
    std::erase(s, '\'');
    return s;
}

// The catalogue's "grotto_scenes" of a check in `stage`.
std::vector<TpScene> scenes_in(const json& check, const std::string& stage) {
    std::vector<TpScene> scenes;
    if (!stage.starts_with("D_SB") || !check.contains("grotto_scenes") ||
        !check["grotto_scenes"].is_array())
    {
        return scenes;
    }
    for (const json& s : check["grotto_scenes"]) {
        if (s.is_object() && s.contains("stage") && s["stage"] == stage && s.contains("room") &&
            s["room"].is_number_integer() && s.contains("layer") &&
            s["layer"].is_number_integer())
        {
            scenes.push_back({s["room"].get<int>(), s["layer"].get<int>()});
        }
    }
    return scenes;
}

}  // namespace

bool parse_tptracker_data(std::string_view catalogue, std::string_view positions,
    TpStageChecks& out, std::unordered_map<std::string, std::string>* labels) {
    out.clear();
    const json cat = json::parse(catalogue.begin(), catalogue.end(), nullptr, false);
    const json pos = json::parse(positions.begin(), positions.end(), nullptr, false);
    if (!cat.is_object() || !pos.is_object() || !cat.contains("checks") ||
        !cat["checks"].is_array())
    {
        return false;
    }
    if (labels != nullptr) {
        labels->clear();
        if (cat.contains("stage_labels") && cat["stage_labels"].is_object()) {
            for (const auto& [stage, label] : cat["stage_labels"].items()) {
                if (label.is_string()) {
                    (*labels)[stage] = label.get<std::string>();
                }
            }
        }
    }
    for (const json& c : cat["checks"]) {
        if (!c.is_object() || !c.contains("name") || !c["name"].is_string()) {
            continue;
        }
        const std::string name = c["name"].get<std::string>();
        const auto where = pos.find(name);
        if (where == pos.end() || !where->is_array()) {
            continue;  // TPTracker has nowhere to draw it either
        }
        TpCheck base;
        base.name = name;
        if (c.contains("categories") && c["categories"].is_array()) {
            for (const json& cat : c["categories"]) {
                if (cat.is_string()) {
                    base.cats |= category_bit(cat.get<std::string>());
                }
            }
        }
        if (c.contains("flags") && c["flags"].is_array() && !c["flags"].empty()) {
            const json& f = c["flags"][0];
            if (f.is_object() && f.contains("kind") && f["kind"].is_string() &&
                f.contains("flag") && f["flag"].is_number_integer())
            {
                base.kind = kind_from(f["kind"].get<std::string>());
                base.flag = f["flag"].get<int>();
                base.save = f.contains("save") && f["save"].is_number_integer()
                    ? f["save"].get<int>()
                    : -1;
                if (base.kind != FlagKind::Event && base.save < 0) {
                    base.kind = FlagKind::None;  // nothing to read it from
                }
            }
        }
        for (const json& p : *where) {
            if (!p.is_object()) {
                continue;
            }
            // The check inside its own stage ...
            if (p.contains("stage") && p["stage"].is_string() && p.contains("pos")) {
                TpCheck at = base;
                const bool placed = p.contains("room") && p["room"].is_number_integer();
                at.room = placed ? p["room"].get<int>() : -1;
                // (a [0,0,0] position marked not "local" is "somewhere in this stage": not drawn)
                const bool local =
                    !p.contains("local") || !p["local"].is_boolean() || p["local"].get<bool>();
                if (local && read_pos(p["pos"], at.pos) && at.room >= 0) {
                    if (!p.contains("world_pos") || !read_pos(p["world_pos"], at.mapPos)) {
                        std::copy_n(at.pos, 3, at.mapPos);
                    }
                    const std::string stage = p["stage"].get<std::string>();
                    at.scenes = scenes_in(c, stage);
                    out[stage].push_back(std::move(at));
                }
            }
            // ... and, for an interior, at its entrance in the overworld.
            if (p.contains("overworld") && p["overworld"].is_object()) {
                const json& o = p["overworld"];
                TpCheck at = base;
                at.room = o.contains("room") && o["room"].is_number_integer()
                    ? o["room"].get<int>()
                    : -1;
                if (o.contains("stage") && o["stage"].is_string() && o.contains("pos") &&
                    read_pos(o["pos"], at.pos) && at.room >= 0)
                {
                    at.entrance = true;
                    std::copy_n(at.pos, 3, at.mapPos);
                    out[o["stage"].get<std::string>()].push_back(std::move(at));
                }
            }
        }
    }
    for (auto& [stage, checks] : out) {
        std::stable_partition(
            checks.begin(), checks.end(), [](const TpCheck& c) { return !c.entrance; });
    }
    return !out.empty();
}

bool room_on_map(int room, const MapScene& scene) {
    if (room == scene.room) {
        return true;
    }
    if (!scene.wholeStage || scene.stage.starts_with("R_")) {
        return false;
    }
    if (scene.stage.starts_with("F_") || scene.stage.starts_with("D_MN")) {
        return true;
    }
    return scene.visited && scene.visited(room);  // caves: the rooms that are drawn
}

bool on_map(const TpCheck& check, const MapScene& scene) {
    if (!check.scenes.empty() &&
        std::none_of(check.scenes.begin(), check.scenes.end(), [&](const TpScene& s) {
            return s.room == scene.room && s.layer == scene.layer;
        }))
    {
        return false;
    }
    return room_on_map(check.room, scene);
}

std::vector<TpTemple> parse_temples(
    std::string_view temples, const std::unordered_map<std::string, std::string>& labels) {
    std::vector<TpTemple> out;
    const json all = json::parse(temples.begin(), temples.end(), nullptr, false);
    if (!all.is_object()) {
        return out;
    }
    for (const auto& [name, t] : all.items()) {
        float pos[3];
        if (!t.is_object() || !t.contains("stage") || !t["stage"].is_string() ||
            !t.contains("pos") || !read_pos(t["pos"], pos))
        {
            continue;
        }
        // "Arbiters Grounds" here is "Arbiter's Grounds" in the labels.
        const auto label = std::find_if(labels.begin(), labels.end(), [&](const auto& l) {
            return l.first.starts_with("D_MN") &&
                without_apostrophes(l.second) == without_apostrophes(name);
        });
        if (label != labels.end()) {
            out.push_back({label->second, t["stage"].get<std::string>(), label->first, pos[0],
                pos[2]});
        }
    }
    return out;
}

}  // namespace dsc::tracker
