#include "seed_lookup.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>

namespace dsc::tracker {
namespace {

std::string base64_decode(const std::string& in) {
    std::string out;
    uint32_t acc = 0;
    uint32_t bits = 0;
    for (const char c : in) {
        uint32_t v;
        if (c >= 'A' && c <= 'Z') v = static_cast<uint32_t>(c - 'A');
        else if (c >= 'a' && c <= 'z') v = static_cast<uint32_t>(c - 'a' + 26);
        else if (c >= '0' && c <= '9') v = static_cast<uint32_t>(c - '0' + 52);
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;  // padding or noise
        acc = (acc << 6U) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFU));
        }
    }
    return out;
}

}  // namespace

std::string seed_name_for_slot(std::string_view randomizerSaveJson, int slot) {
    using nlohmann::json;
    const json j = json::parse(randomizerSaveJson.begin(), randomizerSaveJson.end(), nullptr, false);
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
