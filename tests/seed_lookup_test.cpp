#include "tracker/seed_lookup.hpp"

#include <gtest/gtest.h>

using namespace dsc::tracker;

namespace {
const char* kJson = R"({"slots":[{"blobs":{"seed_hash":"U2hhZCBEZWF0aFN3b3JkIEVsZGlu"}},
 {"blobs":{"seed_hash":"TGl6YWxmb3MgTWlkbmEgQmxpenpldGE="}},{"blobs":{}}],"version":1})";
}

TEST(SeedLookup, DecodesPerSlot) {
    EXPECT_EQ(seed_name_for_slot(kJson, 0), "Shad DeathSword Eldin");
    EXPECT_EQ(seed_name_for_slot(kJson, 1), "Lizalfos Midna Blizzeta");
}

TEST(SeedLookup, MissingGivesEmpty) {
    EXPECT_TRUE(seed_name_for_slot(kJson, 2).empty());
    EXPECT_TRUE(seed_name_for_slot(kJson, 3).empty());
    EXPECT_TRUE(seed_name_for_slot("garbage", 0).empty());
}
