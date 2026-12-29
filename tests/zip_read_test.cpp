#include "tracker/zip_read.hpp"
#include "tracker/tptracker_data.hpp"

#include <gtest/gtest.h>

using namespace dsc::tracker;

namespace {
// zipfile.ZipFile(ZIP_DEFLATED): res/a.json = {"checks":[{"name":"A"}]} x40 + bytes 0..255, res/b.txt = hello
const unsigned char kZip[] = {80,75,3,4,20,0,0,0,8,0,142,154,105,93,216,148,39,225,53,1,0,0,16,5,0,0,10,0,0,0,114,101,115,47,97,46,106,115,111,110,171,86,74,206,72,77,206,46,86,178,138,174,86,202,75,204,77,85,178,82,114,84,170,141,173,85,168,30,149,25,13,131,209,116,48,194,242,2,3,35,19,51,11,43,27,59,7,39,23,55,15,47,31,191,128,160,144,176,136,168,152,184,132,164,148,180,140,172,156,188,130,162,146,178,138,170,154,186,134,166,150,182,142,174,158,190,129,161,145,177,137,169,153,185,133,165,149,181,141,173,157,189,131,163,147,179,139,171,155,187,135,167,151,183,143,175,159,127,64,96,80,112,72,104,88,120,68,100,84,116,76,108,92,124,66,98,82,114,74,106,90,122,70,102,86,118,78,110,94,126,65,97,81,113,73,105,89,121,69,101,85,117,77,109,93,125,67,99,83,115,75,107,91,123,71,103,87,119,79,111,95,255,132,137,147,38,79,153,58,109,250,140,153,179,102,207,153,59,111,254,130,133,139,22,47,89,186,108,249,138,149,171,86,175,89,187,110,253,134,141,155,54,111,217,186,109,251,142,157,187,118,239,217,187,111,255,129,131,135,14,31,57,122,236,248,137,147,167,78,159,57,123,238,252,133,139,151,46,95,185,122,237,250,141,155,183,110,223,185,123,239,254,131,135,143,30,63,121,250,236,249,139,151,175,94,191,121,251,238,253,135,143,159,62,127,249,250,237,251,143,159,191,126,255,249,251,239,63,0,80,75,3,4,20,0,0,0,8,0,142,154,105,93,134,166,16,54,7,0,0,0,5,0,0,0,9,0,0,0,114,101,115,47,98,46,116,120,116,203,72,205,201,201,7,0,80,75,1,2,20,3,20,0,0,0,8,0,142,154,105,93,216,148,39,225,53,1,0,0,16,5,0,0,10,0,0,0,0,0,0,0,0,0,0,0,128,1,0,0,0,0,114,101,115,47,97,46,106,115,111,110,80,75,1,2,20,3,20,0,0,0,8,0,142,154,105,93,134,166,16,54,7,0,0,0,5,0,0,0,9,0,0,0,0,0,0,0,0,0,0,0,128,1,93,1,0,0,114,101,115,47,98,46,116,120,116,80,75,5,6,0,0,0,0,2,0,2,0,111,0,0,0,139,1,0,0,0,0};
std::string expected() {
    std::string s;
    for (int i = 0; i < 40; i++) {
        s += "{\"checks\":[{\"name\":\"A\"}]} ";
    }
    for (int i = 0; i < 256; i++) {
        s.push_back(static_cast<char>(i));
    }
    return s;
}
}  // namespace

TEST(ZipRead, DeflatedEntry) {
    std::string out;
    ASSERT_TRUE(zip_extract({reinterpret_cast<const char*>(kZip), sizeof(kZip)}, "res/a.json", out));
    EXPECT_EQ(out, expected());
}

TEST(ZipRead, OtherEntryAndMissing) {
    std::string out;
    const std::string_view zip(reinterpret_cast<const char*>(kZip), sizeof(kZip));
    ASSERT_TRUE(zip_extract(zip, "res/b.txt", out));
    EXPECT_EQ(out, "hello");
    EXPECT_FALSE(zip_extract(zip, "res/none", out));
    EXPECT_FALSE(zip_extract(zip.substr(0, 40), "res/a.json", out));
}

TEST(TpTrackerData, ChecksByStageWithInteriorEntrance) {
    const char* catalogue = R"({"checks":[
        {"name":"Chest","flags":[{"kind":"chest","flag":4,"save":0}]},
        {"name":"Shop","flags":[{"kind":"event","flag":769}]},
        {"name":"NoPlace","flags":[{"kind":"chest","flag":1,"save":0}]},
        {"name":"NoSave","flags":[{"kind":"item","flag":1}]}]})";
    const char* positions = R"({
        "Chest":[{"stage":"R_SP01","room":4,"pos":[1,2,3],
                  "overworld":{"stage":"F_SP103","room":1,"pos":[10,20,30]}}],
        "Shop":[{"stage":"R_SP01","room":-1,"pos":[0,0,0],
                 "overworld":{"stage":"F_SP103","room":0,"pos":[5,6,7]}}],
        "NoSave":[{"stage":"F_SP103","room":0,"pos":[8,9,10]}]})";
    TpStageChecks m;
    ASSERT_TRUE(parse_tptracker_data(catalogue, positions, m));
    ASSERT_EQ(m["R_SP01"].size(), 1u);  // the stage-less "Shop" position is not drawn there
    EXPECT_EQ(m["R_SP01"][0].kind, FlagKind::Chest);
    EXPECT_EQ(m["R_SP01"][0].save, 0);
    EXPECT_FLOAT_EQ(m["R_SP01"][0].pos[2], 3.0f);
    ASSERT_EQ(m["F_SP103"].size(), 3u);  // NoSave, then Chest and Shop at their entrances
    EXPECT_FLOAT_EQ(m["F_SP103"][1].pos[0], 10.0f);
    EXPECT_EQ(m["F_SP103"][2].kind, FlagKind::Event);
    EXPECT_EQ(m["F_SP103"][2].flag, 769);
    EXPECT_EQ(m["F_SP103"][0].kind, FlagKind::None);  // a chest/item/switch needs its save region
    EXPECT_EQ(m.count("NoPlace"), 0u);
}

TEST(TpTrackerData, InteriorShowsOnlyThePlayersRoom) {
    const char* catalogue = R"json({"checks":[{"name":"Links House Chest"},{"name":"Bo Prize"},
        {"name":"Ranch"},{"name":"Letter"},{"name":"Iza"},
        {"name":"Cave","grotto_scenes":[{"stage":"D_SB05","room":0,"layer":2}]}]})json";
    const char* positions = R"json({
        "Links House Chest":[{"stage":"R_SP01","room":4,"pos":[1,2,3],
            "overworld":{"stage":"F_SP103","room":1,"pos":[10,20,30]}}],
        "Bo Prize":[{"stage":"R_SP01","room":0,"pos":[1,2,3]}],
        "Ranch":[{"stage":"F_SP103","room":1,"pos":[1,2,3],"world_pos":[101,2,203]}],
        "Letter":[{"stage":"R_SP01","room":2,"pos":[4,5,6]},{"stage":"R_SP01","room":2,"pos":[7,8,9]}],
        "Iza":[{"stage":"R_SP01","room":4,"pos":[0,0,0],"local":false}],
        "Cave":[{"stage":"D_SB05","room":0,"pos":[1,2,3]}]})json";
    TpStageChecks m;
    ASSERT_TRUE(parse_tptracker_data(catalogue, positions, m));
    ASSERT_EQ(m["R_SP01"].size(), 4u);  // not "Iza", which has no place of its own
    MapScene scene;
    scene.stage = "R_SP01";
    scene.room = 4;
    scene.wholeStage = true;  // even then: the houses lie on top of each other
    scene.visited = [](int) { return true; };
    EXPECT_TRUE(on_map(m["R_SP01"][0], scene));
    EXPECT_FALSE(on_map(m["R_SP01"][1], scene));
    EXPECT_FALSE(on_map(m["R_SP01"][2], scene));

    ASSERT_EQ(m["F_SP103"].size(), 2u);  // the entrance last, its position used as it is
    EXPECT_FALSE(m["F_SP103"][0].entrance);
    EXPECT_FLOAT_EQ(m["F_SP103"][0].pos[0], 1.0f);
    EXPECT_FLOAT_EQ(m["F_SP103"][0].mapPos[0], 101.0f);
    EXPECT_TRUE(m["F_SP103"][1].entrance);
    EXPECT_FLOAT_EQ(m["F_SP103"][1].mapPos[0], 10.0f);
    scene.stage = "F_SP103";
    scene.room = 0;
    EXPECT_TRUE(on_map(m["F_SP103"][0], scene));
    scene.wholeStage = false;
    EXPECT_FALSE(on_map(m["F_SP103"][0], scene));

    scene.stage = "D_SB05";
    scene.layer = 1;  // another cave made from the same stage
    EXPECT_FALSE(on_map(m["D_SB05"][0], scene));
    scene.layer = 2;
    EXPECT_TRUE(on_map(m["D_SB05"][0], scene));
}

TEST(TpTrackerData, Temples) {
    const std::unordered_map<std::string, std::string> labels = {
        {"D_MN10", "Arbiter's Grounds"}, {"D_MN10A", "Stallord Arena"}};
    const std::vector<TpTemple> t = parse_temples(
        R"({"Arbiters Grounds":{"stage":"F_SP118","room":3,"pos":[1,2,3]},"Nowhere":{}})", labels);
    ASSERT_EQ(t.size(), 1u);
    EXPECT_EQ(t[0].dungeon, "D_MN10");
    EXPECT_EQ(t[0].name, "Arbiter's Grounds");
    EXPECT_EQ(t[0].stage, "F_SP118");
    EXPECT_FLOAT_EQ(t[0].z, 3.0f);
    EXPECT_TRUE(parse_temples("{", labels).empty());
}

TEST(TpTrackerData, Malformed) {
    TpStageChecks m;
    EXPECT_FALSE(parse_tptracker_data("{", "{}", m));
    EXPECT_FALSE(parse_tptracker_data(R"({"checks":[]})", "{}", m));
}
