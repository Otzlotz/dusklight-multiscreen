#include "rando_logic.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <iterator>
#include <utility>
#include <vector>

namespace dsc::tracker {
namespace {

using nlohmann::json;

// The state an area is reached in, as a set of these.
enum FormTime : uint8_t {
    HumanDay = 1,
    HumanNight = 2,
    WolfDay = 4,
    WolfNight = 8,
    TwilightWolf = 16,
    TwilightHuman = 32,
    Human = HumanDay | HumanNight,
    Wolf = WolfDay | WolfNight,
    Day = HumanDay | WolfDay,
    Night = HumanNight | WolfNight,
    AnyForm = Human | Wolf,
    Twilight = TwilightWolf | TwilightHuman,
};

enum class Op : uint8_t {
    False,
    True,
    Unknown,  // true only when assuming the best
    Trick,    // true only when tricks are allowed
    And,
    Or,
    Form,     // a = FormTime mask
    Item,     // a = item, b = count
    Event,    // a = event
    Macro,    // a = macro
    Bugs,     // b = count
    Dungeons  // b = count
};

struct Node {
    Op op = Op::Unknown;
    int a = 0;
    int b = 0;
    std::vector<Node> args;
};

// Tricks the logic can be told to expect. While a seed has them off, a check that needs one is
// "possible, but out of logic". The macros are the ones the randomizer keeps for tricks it has no
// setting for yet (they read "Impossible").
constexpr const char* kTrickSettings[] = {"Back Slice as Sword", "Ball and Chain Webs"};
constexpr const char* kTrickMacros[] = {"Can Do Niche Stuff", "Can Do Difficult Combat"};

constexpr const char* kCompletion[] = {"Can Complete Forest Temple", "Can Complete Goron Mines",
    "Can Complete Lakebed Temple", "Can Complete Arbiters Grounds", "Can Complete Snowpeak Ruins",
    "Can Complete Temple of Time", "Can Complete City in the Sky",
    "Can Complete Palace of Twilight"};

constexpr int kMaxDepth = 64;
constexpr size_t kMaxExpression = 16384;

template <size_t N>
bool one_of(const char* const (&list)[N], const std::string& s) {
    return std::any_of(std::begin(list), std::end(list), [&](const char* x) { return s == x; });
}

std::string_view trim(std::string_view s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

// Requirements write names with underscores.
std::string words(std::string_view s) {
    std::string out(trim(s));
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

bool to_int(std::string_view s, int& out) {
    s = trim(s);
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && end == s.data() + s.size();
}

std::string text_of(const json& j) {
    return j.is_string() ? j.get<std::string>() : j.dump();
}

}  // namespace

SettingsMap parse_settings_map(std::string_view text) {
    SettingsMap out;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        const size_t colon = line.find(": ");
        if (colon == std::string_view::npos || line[0] == ' ' || line[0] == '#' || line[0] == '-') {
            continue;
        }
        std::string_view value = trim(line.substr(colon + 2));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
            value.back() == value.front())
        {
            value = value.substr(1, value.size() - 2);
        }
        out.insert_or_assign(std::string(trim(line.substr(0, colon))), std::string(value));
    }
    return out;
}

struct RandoLogic::Impl {
    struct Exit {
        int to = -1;
        bool shuffled = false;  // leads somewhere else in this seed; where is not known
        Node need;
    };
    struct Event {
        int id = 0;
        Node need;
    };
    struct Area {
        std::vector<Exit> exits;
        std::vector<Event> events;
        int accessEvent = -1;  // "Can Access <area>", when something asks for it
        int province = -1;     // index into provinces while it has a twilight, else -1
        bool changeTime = false;
        bool transform = true;
        bool shuffledInto = false;  // a shuffled entrance's target: reachable from who knows where
    };
    struct Access {
        int area = -1;
        Node need;
    };
    struct Check {
        std::string name;
        std::vector<Access> access;
    };

    // One way of looking at what is not certain: three passes give the four answers.
    struct Pass {
        bool tricks = false;
        bool best = false;  // assume the best about everything unknown
        std::vector<uint8_t> forms;
        std::vector<uint8_t> events;
    };

    json catalogue;
    SettingsMap settings;
    bool noLogic = false;
    bool ready = false;

    std::vector<Area> areas;
    std::vector<Check> checks;
    std::vector<Node> macros;
    std::vector<Node> provinces;  // "Can Complete <province> Twilight"
    std::vector<std::string> itemNames;
    std::vector<std::string> eventNames;
    std::unordered_map<std::string, int> areaIds, macroIds, itemIds, eventIds, provinceIds;
    std::vector<std::string> compiling;  // macros being compiled, outermost first
    std::vector<int> bugs;               // item ids of the golden bugs
    std::array<int, std::size(kCompletion)> completion{};
    int crystal = 0;
    int hearts = 0;
    int root = -1;

    std::vector<ItemCount> owned;  // by item id
    std::unordered_map<std::string, Reach> result;

    static int intern(const std::string& name, std::vector<std::string>& names,
        std::unordered_map<std::string, int>& ids) {
        const auto [it, added] = ids.try_emplace(name, static_cast<int>(names.size()));
        if (added) {
            names.push_back(name);
        }
        return it->second;
    }
    int item(const std::string& name) { return intern(name, itemNames, itemIds); }
    int event(const std::string& name) { return intern(name, eventNames, eventIds); }

    // ---- compiling requirement strings ----

    static Node constant(bool v) { return {v ? Op::True : Op::False, 0, 0, {}}; }

    // Splits at `word` (" and ", " or ") outside parentheses. False on unbalanced ones.
    static bool split(std::string_view s, std::string_view word, std::vector<std::string_view>& out) {
        out.clear();
        int depth = 0;
        size_t from = 0;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '(') {
                depth++;
            } else if (s[i] == ')' && --depth < 0) {
                return false;
            } else if (depth == 0 && s.compare(i, word.size(), word) == 0) {
                out.push_back(s.substr(from, i - from));
                i += word.size() - 1;
                // Keep the trailing space: it also starts the next operator.
                from = i;
                i--;
            }
        }
        out.push_back(s.substr(from));
        return depth == 0;
    }

    Node compile(std::string_view s, int depth = 0) {
        s = trim(s);
        if (s.empty() || depth > kMaxDepth || s.size() > kMaxExpression) {
            return {};
        }
        std::vector<std::string_view> parts;
        for (const auto& [word, op] : {std::pair{" or ", Op::Or}, std::pair{" and ", Op::And}}) {
            if (!split(s, word, parts)) {
                return {};
            }
            if (parts.size() > 1) {
                Node n{op, 0, 0, {}};
                for (const std::string_view p : parts) {
                    n.args.push_back(compile(p, depth + 1));
                }
                return n;
            }
        }
        if (s.front() == '(' && s.back() == ')') {
            return compile(s.substr(1, s.size() - 2), depth + 1);
        }
        return atom(s);
    }

    // A count that is a number or the name of a setting holding one.
    bool number(std::string_view s, int& out) const {
        const auto it = settings.find(words(s));
        return to_int(it == settings.end() ? s : std::string_view(it->second), out);
    }

    Node atom(std::string_view raw) {
        const std::string s = words(raw);
        if (s == "Nothing" || s == "True") return constant(true);
        if (s == "Impossible" || s == "False") return constant(false);
        if (s == "Human Link") return {Op::Form, Human, 0, {}};
        if (s == "Wolf Link") return {Op::Form, Wolf, 0, {}};
        if (s == "Twilight Human") return {Op::Form, TwilightHuman, 0, {}};
        if (s == "Twilight Wolf") return {Op::Form, TwilightWolf, 0, {}};
        if (s == "Twilight") return {Op::Form, Twilight, 0, {}};
        if (s == "Day") return {Op::Form, Day, 0, {}};
        if (s == "Night") return {Op::Form, Night, 0, {}};
        if (s.size() > 2 && s.front() == '\'' && s.back() == '\'') {
            return {Op::Event, event(s.substr(1, s.size() - 2)), 0, {}};
        }
        if (s.back() == ')') {
            const size_t open = s.find('(');
            const std::string fn = s.substr(0, open);
            const std::string arg = s.substr(open + 1, s.size() - open - 2);
            int n = 0;
            if (fn == "count") {
                const size_t comma = arg.find(',');
                if (comma == std::string::npos || !number(arg.substr(comma + 1), n)) {
                    return {};
                }
                return {Op::Item, item(std::string(trim(arg.substr(0, comma)))), n, {}};
            }
            if (!number(arg, n)) {
                return {};
            }
            if (fn == "hearts") return {Op::Item, hearts, n, {}};
            if (fn == "golden bugs") return {Op::Bugs, 0, n, {}};
            if (fn == "dungeons completed") return {Op::Dungeons, 0, n, {}};
            return {};
        }
        for (const std::string_view op : {"==", "!=", ">=", "<="}) {
            const size_t at = s.find(op);
            if (at != std::string::npos) {
                return compare(std::string(trim(std::string_view(s).substr(0, at))), op,
                    std::string(trim(std::string_view(s).substr(at + 2))));
            }
        }
        // A macro may be named after the item it is about ("Lantern: Lantern and ..."): inside
        // itself the name means the item.
        if (catalogue["macros"].contains(s) &&
            std::find(compiling.begin(), compiling.end(), s) == compiling.end() &&
            compiling.size() < static_cast<size_t>(kMaxDepth))
        {
            return {Op::Macro, macro(s), 0, {}};
        }
        return {Op::Item, item(s), 1, {}};
    }

    int macro(const std::string& name) {
        const auto it = macroIds.find(name);
        if (it != macroIds.end()) {
            return it->second;
        }
        compiling.push_back(name);
        Node n = compile(text_of(catalogue["macros"][name]));
        compiling.pop_back();
        if (n.op == Op::False && one_of(kTrickMacros, name)) {
            n.op = Op::Trick;
        }
        const int id = static_cast<int>(macros.size());
        macros.push_back(std::move(n));
        macroIds.emplace(name, id);
        return id;
    }

    Node compare(const std::string& key, std::string_view op, const std::string& wanted) const {
        const auto it = settings.find(key);
        if (it == settings.end() || it->second == "Random") {
            return {};
        }
        const std::string& actual = it->second;
        if (op == "==") {
            if (actual != wanted && wanted == "On" && one_of(kTrickSettings, key)) {
                return {Op::Trick, 0, 0, {}};
            }
            return constant(actual == wanted);
        }
        if (op == "!=") {
            return constant(actual != wanted);
        }
        // Ordered by the position in the setting's list of options, else as numbers.
        int a = -1;
        int b = -1;
        const auto options = catalogue.find("setting_options");
        if (options != catalogue.end() && options->is_object() && options->contains(key) &&
            (*options)[key].is_array())
        {
            const json& list = (*options)[key];
            for (size_t i = 0; i < list.size(); i++) {
                if (list[i].is_string()) {
                    a = list[i] == actual ? static_cast<int>(i) : a;
                    b = list[i] == wanted ? static_cast<int>(i) : b;
                }
            }
        }
        if ((a < 0 || b < 0) && (!to_int(actual, a) || !to_int(wanted, b))) {
            return {};
        }
        return constant(op == ">=" ? a >= b : a <= b);
    }

    // ---- loading ----

    std::string setting(const std::string& key) const {
        const auto it = settings.find(key);
        return it == settings.end() ? std::string("Off") : it->second;
    }

    // "Parent -> Target" of every entrance this seed leads elsewhere.
    std::unordered_map<std::string, bool> shuffled_exits() const {
        std::unordered_map<std::string, bool> out;
        const auto edges = catalogue.find("entrance_edges");
        if (edges == catalogue.end() || !edges->is_array()) {
            return out;
        }
        const std::string castle = "Castle Town North Inside Barrier -> Hyrule Castle Entrance";
        for (const json& e : *edges) {
            if (!e.is_object()) {
                continue;
            }
            const std::string type = e.value("type", std::string());
            const std::string id = e.value("id", std::string());
            const std::string how = setting(
                type == "Spawn" ? "Randomize Starting Spawn" : "Randomize " + type + " Entrances");
            if (how == "Off" || type == "Warp Portal") {
                continue;
            }
            if (type == "Dungeon" && how == "On" &&
                (id == castle || e.value("reverse", std::string()) == castle))
            {
                continue;  // Hyrule Castle only moves with "On + Hyrule Castle"
            }
            out[id] = true;
        }
        return out;
    }

    bool load() {
        for (const char* key : {"areas", "checks"}) {
            if (!catalogue.is_object() || !catalogue.contains(key) || !catalogue[key].is_array()) {
                return false;
            }
        }
        if (!catalogue.contains("macros") || !catalogue["macros"].is_object() ||
            !settings.contains("Logic Rules"))
        {
            return false;
        }
        noLogic = setting("Logic Rules") == "No Logic";
        crystal = item("Shadow Crystal");
        hearts = item("Heart Count");
        for (size_t i = 0; i < std::size(kCompletion); i++) {
            completion[i] = event(kCompletion[i]);
        }
        if (catalogue.contains("items") && catalogue["items"].is_array()) {
            for (const json& i : catalogue["items"]) {
                const int id = i.is_object() ? i.value("Id", 0) : 0;
                if (id >= 0xC0 && id <= 0xD7) {  // the 24 golden bugs
                    bugs.push_back(item(i.value("Name", std::string())));
                }
            }
        }
        for (const json& a : catalogue["areas"]) {
            if (!a.is_object() || !a.contains("Name") || !a["Name"].is_string() ||
                !areaIds.try_emplace(a["Name"].get<std::string>(), static_cast<int>(areaIds.size()))
                     .second)
            {
                return false;
            }
        }
        const auto rootIt = areaIds.find("Root");
        if (rootIt == areaIds.end()) {
            return false;
        }
        root = rootIt->second;
        areas.resize(areaIds.size());
        const auto shuffled = shuffled_exits();
        const bool transformAnywhere = setting("Logic Transform Anywhere") == "On";
        size_t index = 0;
        for (const json& a : catalogue["areas"]) {
            const std::string name = a["Name"].get<std::string>();
            Area& area = areas[index++];
            const std::string transform = a.value("Can Transform", std::string("Always"));
            area.transform =
                transform == "Always" || (transform == "If Transform Anywhere" && transformAnywhere);
            area.changeTime = a.value("Can Change Time", false);
            if (a.contains("Twilight") && a["Twilight"].is_string()) {
                const std::string done =
                    "Can Complete " + a["Twilight"].get<std::string>() + " Twilight";
                const auto [it, added] =
                    provinceIds.try_emplace(done, static_cast<int>(provinces.size()));
                if (added) {
                    provinces.push_back(compile(done));
                }
                area.province = it->second;
            }
            if (a.contains("Events") && a["Events"].is_object()) {
                for (const auto& [ev, need] : a["Events"].items()) {
                    area.events.push_back({event(ev), compile(text_of(need))});
                }
            }
            if (a.contains("Exits") && a["Exits"].is_object()) {
                for (const auto& [target, need] : a["Exits"].items()) {
                    const auto to = areaIds.find(target);
                    if (to == areaIds.end()) {
                        continue;
                    }
                    const bool moved = shuffled.contains(name + " -> " + target);
                    area.exits.push_back({to->second, moved, compile(text_of(need))});
                    if (moved) {
                        areas[static_cast<size_t>(to->second)].shuffledInto = true;
                    }
                }
            }
        }
        for (const json& c : catalogue["checks"]) {
            if (!c.is_object() || !c.contains("name") || !c["name"].is_string()) {
                continue;
            }
            Check check{c["name"].get<std::string>(), {}};
            if (c.contains("access") && c["access"].is_array()) {
                for (const json& r : c["access"]) {
                    if (!r.is_object() || !r.contains("requirement")) {
                        continue;
                    }
                    const auto at = areaIds.find(r.value("area", std::string()));
                    check.access.push_back({at == areaIds.end() ? -1 : at->second,
                        compile(text_of(r["requirement"]))});
                }
            }
            checks.push_back(std::move(check));
        }
        // "Can Access <area>" is not written down anywhere: it holds once the area is reached.
        for (size_t i = 0; i < eventNames.size(); i++) {
            constexpr std::string_view kPrefix = "Can Access ";
            if (eventNames[i].starts_with(kPrefix)) {
                const auto at = areaIds.find(eventNames[i].substr(kPrefix.size()));
                if (at != areaIds.end()) {
                    areas[static_cast<size_t>(at->second)].accessEvent = static_cast<int>(i);
                }
            }
        }
        // Everything is compiled now; the JSON is the bulk of the memory.
        catalogue = json();
        return !checks.empty();
    }

    // ---- searching ----

    int count(int id, const Pass& p) const {
        const ItemCount& c = owned[static_cast<size_t>(id)];
        return p.best ? c.maybe : c.have;
    }

    bool holds(const Node& n, uint8_t forms, const Pass& p) const {
        switch (n.op) {
        case Op::False: return false;
        case Op::True: return true;
        case Op::Unknown: return p.best;
        case Op::Trick: return p.tricks;
        case Op::And:
            return std::all_of(n.args.begin(), n.args.end(),
                [&](const Node& x) { return holds(x, forms, p); });
        case Op::Or:
            return std::any_of(n.args.begin(), n.args.end(),
                [&](const Node& x) { return holds(x, forms, p); });
        case Op::Form: return (forms & n.a) != 0;
        case Op::Item: return count(n.a, p) >= n.b;
        case Op::Event: return p.events[static_cast<size_t>(n.a)] != 0;
        case Op::Macro: return holds(macros[static_cast<size_t>(n.a)], forms, p);
        case Op::Bugs:
            return std::count_if(bugs.begin(), bugs.end(),
                       [&](int id) { return count(id, p) > 0; }) >= n.b;
        case Op::Dungeons:
            return std::count_if(completion.begin(), completion.end(), [&](int id) {
                return p.events[static_cast<size_t>(id)] != 0;
            }) >= n.b;
        }
        return false;
    }

    bool cleared(int province, const Pass& p) const {
        return province < 0 || holds(provinces[static_cast<size_t>(province)], AnyForm, p);
    }

    // What an area reached in `forms` can also be stood in: waiting changes the time, the Shadow
    // Crystal the form.
    uint8_t expand(const Area& a, uint8_t forms, bool isCleared, const Pass& p) const {
        const bool turn = a.transform && count(crystal, p) > 0;
        if (!isCleared) {
            return turn && (forms & Twilight) ? forms | Twilight : forms;
        }
        for (int i = 0; i < 2; i++) {
            if (a.changeTime) {
                forms |= (forms & Human) ? Human : 0;
                forms |= (forms & Wolf) ? Wolf : 0;
            }
            if (turn) {
                forms |= (forms & Day) ? Day : 0;
                forms |= (forms & Night) ? Night : 0;
            }
        }
        return forms;
    }

    // The forms in which `need` lets the player through an exit, one at a time: whoever walks
    // through is either human or wolf.
    uint8_t passes(const Node& need, uint8_t forms, const Pass& p) const {
        uint8_t out = 0;
        for (uint8_t f = 1; f <= TwilightHuman; f = static_cast<uint8_t>(f << 1)) {
            if ((forms & f) && holds(need, f, p)) {
                out |= f;
            }
        }
        return out;
    }

    bool step_exit(const Area& from, uint8_t forms, bool fromCleared, const Exit& x, Pass& p) const {
        if (x.shuffled) {
            return false;
        }
        const Area& to = areas[static_cast<size_t>(x.to)];
        const bool toCleared = cleared(to.province, p);
        uint8_t arrive = 0;
        if (toCleared) {
            arrive = passes(x.need, forms & AnyForm, p);
        } else {
            // Link keeps his form into the twilight, and the exit's requirement may also be met
            // by the twilight on its far side.
            if (fromCleared || from.province == to.province) {
                forms |= Twilight;
            }
            const uint8_t through = passes(x.need, forms, p);
            arrive |= (through & (Wolf | TwilightWolf)) ? TwilightWolf : 0;
            arrive |= (through & (Human | TwilightHuman)) ? TwilightHuman : 0;
        }
        uint8_t& have = p.forms[static_cast<size_t>(x.to)];
        const uint8_t next = arrive == 0 ? have : expand(to, have | arrive, toCleared, p);
        const bool changed = next != have;
        have = next;
        return changed;
    }

    void search(Pass& p) const {
        p.forms.assign(areas.size(), 0);
        p.events.assign(eventNames.size(), 0);
        p.forms[static_cast<size_t>(root)] = AnyForm;
        if (p.best) {
            for (size_t i = 0; i < areas.size(); i++) {
                if (areas[i].shuffledInto) {
                    p.forms[i] = AnyForm | Twilight;
                }
            }
        }
        // Everything only ever becomes true, so repeating until nothing changes ends.
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t i = 0; i < areas.size(); i++) {
                const Area& a = areas[i];
                if (p.forms[i] == 0) {
                    continue;
                }
                // A province cleared meanwhile opens in the forms it is entered with, which its
                // entrances bring in on their next turn.
                const bool isCleared = cleared(a.province, p);
                const auto happen = [&](int id) {
                    uint8_t& e = p.events[static_cast<size_t>(id)];
                    changed |= e == 0;
                    e = 1;
                };
                if (a.accessEvent >= 0) {
                    happen(a.accessEvent);
                }
                for (const Event& e : a.events) {
                    if (!p.events[static_cast<size_t>(e.id)] && holds(e.need, p.forms[i], p)) {
                        happen(e.id);
                    }
                }
                for (const Exit& x : a.exits) {
                    changed |= step_exit(a, p.forms[i], isCleared, x, p);
                }
            }
        }
    }

    bool reached(const Check& c, const Pass& p) const {
        return std::any_of(c.access.begin(), c.access.end(), [&](const Access& r) {
            if (r.area < 0) {
                return p.best;
            }
            const uint8_t forms = p.forms[static_cast<size_t>(r.area)];
            return forms != 0 && holds(r.need, forms, p);
        });
    }

    void solve(const Inventory& items) {
        owned.assign(itemNames.size(), ItemCount(0, INT_MAX));
        for (size_t i = 0; i < itemNames.size(); i++) {
            const auto it = items.find(itemNames[i]);
            if (it != items.end()) {
                owned[i] = it->second;
            }
        }
        result.clear();
        if (noLogic) {
            for (const Check& c : checks) {
                result[c.name] = Reach::Yes;
            }
            return;
        }
        Pass sure{false, false, {}, {}};
        Pass tricky{true, false, {}, {}};
        Pass best{true, true, {}, {}};
        search(sure);
        search(tricky);
        search(best);
        for (const Check& c : checks) {
            result[c.name] = c.access.empty()  ? Reach::Unknown
                             : reached(c, sure)   ? Reach::Yes
                             : reached(c, tricky) ? Reach::Tricks
                             : reached(c, best)   ? Reach::Unknown
                                                  : Reach::No;
        }
    }
};

RandoLogic::RandoLogic() = default;
RandoLogic::~RandoLogic() = default;
RandoLogic::RandoLogic(RandoLogic&&) noexcept = default;
RandoLogic& RandoLogic::operator=(RandoLogic&&) noexcept = default;

bool RandoLogic::load(std::string_view catalogue, const SettingsMap& settings) {
    m = std::make_unique<Impl>();
    m->catalogue = json::parse(catalogue.begin(), catalogue.end(), nullptr, false);
    m->settings = settings;
    try {
        m->ready = m->load();
    } catch (const json::exception&) {
        m->ready = false;  // a field of another type than expected
    }
    if (!m->ready) {
        m.reset();
    }
    return m != nullptr;
}

bool RandoLogic::loaded() const {
    return m != nullptr;
}

void RandoLogic::solve(const Inventory& items) {
    if (m) {
        m->solve(items);
    }
}

Reach RandoLogic::reach(const std::string& check) const {
    if (!m) {
        return Reach::Unknown;
    }
    const auto it = m->result.find(check);
    return it == m->result.end() ? Reach::Unknown : it->second;
}

}  // namespace dsc::tracker
