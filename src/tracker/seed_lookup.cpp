#include "seed_lookup.hpp"

#include <nlohmann/json.hpp>

namespace dsc::tracker {
namespace {

std::string base64_decode(const std::string& in) {
    std::string out;
    unsigned acc = 0;
    int bits = 0;
    for (const char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;  // padding or noise
        acc = (acc << 6) | static_cast<unsigned>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

}  // namespace

std::string seed_name_for_slot(std::string_view json_text, int slot) {
    using json = nlohmann::json;
    const json j = json::parse(json_text.begin(), json_text.end(), nullptr, false);
    if (!j.is_object() || !j.contains("slots") || !j["slots"].is_array() || slot < 0 ||
        static_cast<size_t>(slot) >= j["slots"].size())
    {
        return {};
    }
    const json& s = j["slots"][static_cast<size_t>(slot)];
    if (!s.is_object() || !s.contains("blobs") || !s["blobs"].is_object() ||
        !s["blobs"].contains("seed_hash") || !s["blobs"]["seed_hash"].is_string())
    {
        return {};
    }
    return base64_decode(s["blobs"]["seed_hash"].get<std::string>());
}

}  // namespace dsc::tracker
