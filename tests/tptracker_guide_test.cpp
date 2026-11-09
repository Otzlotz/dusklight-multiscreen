#include "dusk/guide/guide_doc.hpp"
#include <algorithm>
#include "tracker/tptracker_guide.hpp"

#include <gtest/gtest.h>

using namespace dsc::tracker;

namespace {
const char* kCatalogue = R"({"checks":[
 {"name":"Wooden Sword Chest","group":"Ordona Province"},
 {"name":"Links Basement Chest","group":"Ordona Province"},
 {"name":"Forest Temple Map","group":"Forest Temple"},
 {"name":"No Directions","group":"Forest Temple"}]})";
const char* kGuides = R"({"upstream_revision":"f0b121a35b8b","checks":{
 "Wooden Sword Chest":{"steps":["In Link's house <main floor> & more."]},
 "Links Basement Chest":{"steps":["Climb down.","Use the Lantern."]},
 "Forest Temple Map":{"steps":["Room 1."]}}})";
}  // namespace

TEST(TpGuide, SectionsPerGroupAndSteps) {
    const std::string html = build_check_guide_html(kCatalogue, kGuides);
    ASSERT_FALSE(html.empty());
    EXPECT_NE(html.find("&lt;main floor&gt; &amp; more."), std::string::npos);
    EXPECT_EQ(html.find("No Directions"), std::string::npos);
    const dusk::guide::Document doc = dusk::guide::convert_html(html, "");
    EXPECT_EQ(doc.title, "TPTracker Check Guide");
    std::vector<std::string> titles;
    for (const auto& s : doc.sections) {
        titles.push_back(s.title);
    }
    EXPECT_NE(std::find(titles.begin(), titles.end(), "Ordona Province"), titles.end());
    EXPECT_NE(std::find(titles.begin(), titles.end(), "Forest Temple"), titles.end());
}

TEST(TpGuide, MalformedGivesEmpty) {
    EXPECT_TRUE(build_check_guide_html("nope", kGuides).empty());
    EXPECT_TRUE(build_check_guide_html(kCatalogue, "{}").empty());
}
