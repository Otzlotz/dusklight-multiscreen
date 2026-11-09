#include "tptracker_data.hpp"

#include "seed_settings.hpp"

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
                // (a [0,0,0] position with room -1 is "somewhere in this stage": not drawn)
                if (read_pos(p["pos"], at.pos) && at.room >= 0) {
                    out[p["stage"].get<std::string>()].push_back(at);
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
                    out[o["stage"].get<std::string>()].push_back(at);
                }
            }
        }
    }
    return !out.empty();
}

}  // namespace dsc::tracker
