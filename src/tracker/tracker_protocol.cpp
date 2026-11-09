#include "tracker_protocol.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>

namespace dsc::tracker {
namespace {

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool parse_int(std::string_view s, long long& out) {
    s = trim(s);
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && ptr == s.data() + s.size();
}

// Reads a field without throwing: another mod's data must never take this one down, whatever
// type it turns out to have.
template <typename T>
T number_or(const nlohmann::json& obj, const char* name, T fallback) {
    const auto it = obj.find(name);
    return it != obj.end() && it->is_number() ? it->get<T>() : fallback;
}

}  // namespace

std::string build_get_request(std::string_view path) {
    std::string req = "GET ";
    req += path;
    // The tracker only accepts a loopback Host header (DNS-rebinding protection).
    req += " HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: application/json\r\nConnection: close\r\n\r\n";
    return req;
}

HttpResponse parse_http_response(std::string_view raw, bool closed) {
    HttpResponse res;
    const std::size_t headEnd = raw.find("\r\n\r\n");
    if (headEnd == std::string_view::npos) {
        return res;
    }
    const std::string_view head = raw.substr(0, headEnd);
    const std::string_view body = raw.substr(headEnd + 4);

    // Status line: HTTP/1.x <code> <reason>
    const std::size_t lineEnd = head.find("\r\n");
    const std::string_view statusLine = head.substr(0, lineEnd);
    if (statusLine.rfind("HTTP/1.", 0) != 0) {
        return res;
    }
    const std::size_t sp = statusLine.find(' ');
    long long code = 0;
    if (sp == std::string_view::npos ||
        !parse_int(statusLine.substr(sp + 1, 3), code))
    {
        return res;
    }
    res.status = static_cast<int>(code);

    long long contentLength = -1;
    bool chunked = false;
    std::size_t pos = lineEnd == std::string_view::npos ? head.size() : lineEnd + 2;
    while (pos < head.size()) {
        std::size_t next = head.find("\r\n", pos);
        if (next == std::string_view::npos) {
            next = head.size();
        }
        const std::string_view line = head.substr(pos, next - pos);
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos) {
            const std::string_view name = trim(line.substr(0, colon));
            const std::string_view value = trim(line.substr(colon + 1));
            if (iequals(name, "Content-Length")) {
                long long n = 0;
                if (parse_int(value, n) && n >= 0) {
                    contentLength = n;
                }
            } else if (iequals(name, "Transfer-Encoding") && iequals(value, "chunked")) {
                chunked = true;
            }
        }
        pos = next + 2;
    }

    if (chunked) {
        return res;  // not used by the tracker; never guess at a framing we do not parse
    }
    if (contentLength >= 0) {
        if (body.size() >= static_cast<std::size_t>(contentLength)) {
            res.body.assign(body.substr(0, static_cast<std::size_t>(contentLength)));
            res.complete = true;
        }
        return res;
    }
    if (closed) {
        res.body.assign(body);
        res.complete = true;
    }
    return res;
}

bool parse_check_places(std::string_view json, bool* done, StagePlaces& out) {
    out.clear();
    if (done != nullptr) {
        *done = false;
    }
    const nlohmann::json doc = nlohmann::json::parse(json, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        return false;
    }
    if (done != nullptr) {
        const auto it = doc.find("done");
        *done = it != doc.end() && it->is_boolean() && it->get<bool>();
    }
    const auto stages = doc.find("stages");
    if (stages == doc.end() || !stages->is_object()) {
        return true;  // still reading the game files: valid, just nothing yet
    }
    for (const auto& [stage, list] : stages->items()) {
        if (!list.is_array()) {
            continue;
        }
        std::vector<CheckPlace>& places = out[stage];
        for (const auto& p : list) {
            if (!p.is_object() || !p.contains("key") || !p["key"].is_string()) {
                continue;
            }
            CheckPlace place;
            place.key = p["key"].get<std::string>();
            place.room = number_or(p, "room", -1);
            place.x = number_or(p, "x", 0.0f);
            place.z = number_or(p, "z", 0.0f);
            place.floor = number_or(p, "floor", 0);
            places.push_back(std::move(place));
        }
    }
    return true;
}

CheckRef parse_check_key(std::string_view key) {
    CheckRef ref;
    const std::size_t a = key.find(':');
    const std::size_t b = a == std::string_view::npos ? a : key.find(':', a + 1);
    if (b == std::string_view::npos) {
        return ref;
    }
    const std::string_view kind = key.substr(0, a);
    long long number = 0;
    if (!parse_int(key.substr(b + 1), number) || number < 0 || number > 0xFFFF) {
        return ref;
    }
    if (kind == "chest") {
        ref.kind = CheckKind::Chest;
    } else if (kind == "freestanding") {
        ref.kind = CheckKind::Freestanding;
    } else if (kind == "poe") {
        ref.kind = CheckKind::Poe;
    } else {
        return ref;
    }
    ref.stage.assign(key.substr(a + 1, b - a - 1));
    ref.number = static_cast<int>(number);
    return ref;
}

}  // namespace dsc::tracker
