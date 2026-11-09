#pragma once

// Talking to the "Dusklight Item Tracker" mod (Aldeus-Vip, MIT,
// github.com/Aldeus-Vip/Item_Tracker_Mod_for_Dusklight_Randomizer), the randomizer tracker in
// Dusklight's mod installer. It serves its data over plain HTTP on the loopback interface
// (default http://127.0.0.1:38100/, docs/protocol.md in its repository). Dusklight's HttpService
// only speaks HTTPS, so the companion fetches it over a NetService TCP stream and parses the
// reply itself.
//
// This file is the pure part: an HTTP/1.1 response parser, the /check-places JSON, and the check
// keys. No game, no SDK, so tests/ exercises it directly.

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dsc::tracker {

inline constexpr int kDefaultPort = 38100;

// The request the client sends for `path` (the tracker answers "Connection: close").
std::string build_get_request(std::string_view path);

struct HttpResponse {
    bool complete = false;  // the whole body is here
    int status = 0;         // 0 until the status line has arrived
    std::string body;
};

// Parses what has been received so far. `closed`: the peer closed the stream, so a body without
// Content-Length ends here. Chunked replies are not used by the tracker and come back incomplete.
HttpResponse parse_http_response(std::string_view raw, bool closed);

// One check where it lies in a stage: /check-places "stages": {"<stage>": [{"key", "room", "x",
// "y", "z", "floor"}]}, positions in the map's coordinates (the tracker applies the room offset the
// way dMapInfo_n::correctionOriginPos does), the same ones the companion's maps use.
struct CheckPlace {
    std::string key;  // the randomizer's check name, e.g. "chest:D_MN05:3"
    int room = -1;    // -1: placed by the stage file
    float x = 0.0f;
    float z = 0.0f;
    int floor = 0;
};

using StagePlaces = std::unordered_map<std::string, std::vector<CheckPlace>>;

// Parses a /check-places reply into `out` (replacing it). `done` says whether the tracker has
// finished reading the game files; until then there are no stages yet. False on malformed JSON.
bool parse_check_places(std::string_view json, bool* done, StagePlaces& out);

// What a check key says about where its "collected" flag lives, as the tracker names them
// (check_places.cpp): chest:<stage>:<box>, freestanding:<stage>:<item bit>, poe:<stage>:<switch>.
enum class CheckKind { Chest, Freestanding, Poe, Other };

struct CheckRef {
    CheckKind kind = CheckKind::Other;
    std::string stage;
    int number = -1;
};

CheckRef parse_check_key(std::string_view key);

}  // namespace dsc::tracker
