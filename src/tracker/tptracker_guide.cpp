#include "tptracker_guide.hpp"

#include <nlohmann/json.hpp>

#include <vector>

namespace dsc::tracker {
namespace {

using json = nlohmann::json;

std::string esc(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (const char c : s) {
        switch (c) {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        default: o += c;
        }
    }
    return o;
}

}  // namespace

std::string build_check_guide_html(std::string_view catalogue, std::string_view guides) {
    const json cat = json::parse(catalogue.begin(), catalogue.end(), nullptr, false);
    const json gd = json::parse(guides.begin(), guides.end(), nullptr, false);
    if (!cat.is_object() || !gd.is_object() || !cat.contains("checks") ||
        !cat["checks"].is_array() || !gd.contains("checks") || !gd["checks"].is_object())
    {
        return {};
    }
    const json& byName = gd["checks"];

    // Group names in order of first appearance, each with its checks.
    struct Group {
        std::string name;
        std::vector<const json*> checks;
    };
    std::vector<Group> groups;
    for (const json& c : cat["checks"]) {
        if (!c.is_object() || !c.contains("name") || !c["name"].is_string() ||
            !byName.contains(c["name"].get<std::string>()))
        {
            continue;
        }
        const std::string group = c.contains("group") && c["group"].is_string()
            ? c["group"].get<std::string>()
            : std::string("Other");
        Group* g = nullptr;
        for (Group& x : groups) {
            if (x.name == group) {
                g = &x;
                break;
            }
        }
        if (g == nullptr) {
            groups.push_back({group, {}});
            g = &groups.back();
        }
        g->checks.push_back(&c);
    }
    if (groups.empty()) {
        return {};
    }

    std::string html =
        "<html><head><meta charset=\"utf-8\"><title>TPTracker Check Guide</title></head><body>\n"
        "<h1>TPTracker Check Guide</h1>\n"
        "<p>How to reach every randomizer check, grouped by area. Directions describe the normal "
        "way to collect a check, not what the logic requires, and use the unmirrored GameCube "
        "layout.</p>\n";
    for (const Group& g : groups) {
        html += "<h2>" + esc(g.name) + "</h2>\n";
        for (const json* c : g.checks) {
            const std::string name = (*c)["name"].get<std::string>();
            const json& entry = byName[name];
            if (!entry.is_object() || !entry.contains("steps") || !entry["steps"].is_array()) {
                continue;
            }
            html += "<h3>" + esc(name) + "</h3>\n<ul>\n";
            for (const json& step : entry["steps"]) {
                if (step.is_string()) {
                    html += "<li>" + esc(step.get<std::string>()) + "</li>\n";
                }
            }
            html += "</ul>\n";
        }
    }
    const std::string rev = gd.contains("upstream_revision") && gd["upstream_revision"].is_string()
        ? gd["upstream_revision"].get<std::string>().substr(0, 7)
        : std::string();
    html += "<h2>Credits</h2>\n<p>Directions are adapted from Gleed's Tracker (MIT licence, "
            "Copyright (c) 2026 Travis Gesslein)" +
        (rev.empty() ? std::string() : ", revision " + esc(rev)) +
        " through TPTracker, which bundles them. See TPTracker's CHECK_GUIDE_SOURCES.txt for the "
        "full licence and the per-check sources.</p>\n</body></html>\n";
    return html;
}

}  // namespace dsc::tracker
