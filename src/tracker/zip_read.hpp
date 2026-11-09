#pragma once

// Reads one file out of a .zip (a Dusklight .dusk mod bundle) without any library: the central
// directory plus raw DEFLATE (RFC 1951). Used to read another mod's bundled data files
// (tptracker_data). Pure, so tests/ exercises it directly.

#include <cstdint>
#include <string>
#include <string_view>

namespace dsc::tracker {

// Raw DEFLATE stream -> `out`. False on a malformed stream.
bool inflate_raw(const uint8_t* data, size_t size, std::string& out);

// `zip` is the whole archive. Finds `entry` (stored or deflated) and writes its content to `out`.
bool zip_extract(std::string_view zip, std::string_view entry, std::string& out);

// Whole file into `out`. False when it cannot be read.
bool read_file(const std::string& path, std::string& out);

}  // namespace dsc::tracker
