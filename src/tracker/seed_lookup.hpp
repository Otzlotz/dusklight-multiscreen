#pragma once

// Which randomizer seed a save slot was started with. The Dusklight Randomizer keeps the seed's
// name in a per-slot blob ("seed_hash", base64) in <save>.mods/dev.twilitrealm.randomizer.json
// beside the memory-card file; the seed's folder under the randomizer's mod_data holds its
// Anti-Spoiler Log, whose header carries the settings. Pure, so tests/ checks it.

#include <string>
#include <string_view>

namespace dsc::tracker {

// The seed name stored for `slot` (0..2) in the randomizer's save file, decoded; empty when the
// file is malformed or that slot has none.
std::string seed_name_for_slot(std::string_view randomizerSaveJson, int slot);

}  // namespace dsc::tracker
