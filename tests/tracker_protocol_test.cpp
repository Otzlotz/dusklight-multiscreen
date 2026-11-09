// Protocol with the Dusklight Item Tracker mod (src/tracker/tracker_protocol.hpp).
//
// The replies come from another mod over a socket: partial reads, odd headers and unexpected JSON
// must all end in "nothing yet" or "not usable", never in a crash or a wrong marker on the map.

#include "tracker/tracker_protocol.hpp"

#include <gtest/gtest.h>

namespace {

using namespace dsc::tracker;

TEST(TrackerHttp, RequestCarriesALoopbackHostAndCloses) {
    const std::string req = build_get_request("/check-places");
    EXPECT_EQ(req.rfind("GET /check-places HTTP/1.1\r\n", 0), 0u);
    EXPECT_NE(req.find("\r\nHost: 127.0.0.1\r\n"), std::string::npos);
    EXPECT_NE(req.find("\r\nConnection: close\r\n"), std::string::npos);
    EXPECT_EQ(req.substr(req.size() - 4), "\r\n\r\n");
}

TEST(TrackerHttp, ContentLengthBody) {
    const std::string raw =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 13\r\n"
        "Connection: close\r\n\r\n{\"done\":true}";
    const HttpResponse r = parse_http_response(raw, false);
    EXPECT_TRUE(r.complete);
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body, "{\"done\":true}");
}

TEST(TrackerHttp, PartialBodyIsNotComplete) {
    const std::string raw = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n{\"do";
    EXPECT_FALSE(parse_http_response(raw, false).complete);
    EXPECT_FALSE(parse_http_response(raw, true).complete);  // closed early: truncated, unusable
}

TEST(TrackerHttp, HeadersNotYetComplete) {
    const HttpResponse r = parse_http_response("HTTP/1.1 200 OK\r\nContent-Le", false);
    EXPECT_FALSE(r.complete);
    EXPECT_EQ(r.status, 0);
}

TEST(TrackerHttp, NoLengthEndsAtClose) {
    const std::string raw = "HTTP/1.1 200 OK\r\n\r\nabc";
    EXPECT_FALSE(parse_http_response(raw, false).complete);
    const HttpResponse r = parse_http_response(raw, true);
    EXPECT_TRUE(r.complete);
    EXPECT_EQ(r.body, "abc");
}

TEST(TrackerHttp, ErrorStatusIsReported) {
    const HttpResponse r =
        parse_http_response("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", false);
    EXPECT_TRUE(r.complete);
    EXPECT_EQ(r.status, 404);
}

TEST(TrackerHttp, ChunkedAndGarbageAreRefused) {
    EXPECT_FALSE(parse_http_response(
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n", true)
                     .complete);
    EXPECT_FALSE(parse_http_response("SSH-2.0-OpenSSH\r\n\r\n", true).complete);
}

TEST(TrackerPlaces, StillReading) {
    bool done = true;
    StagePlaces places;
    ASSERT_TRUE(parse_check_places(R"({"done":false,"read":12,"total":300})", &done, places));
    EXPECT_FALSE(done);
    EXPECT_TRUE(places.empty());
}

TEST(TrackerPlaces, Done) {
    bool done = false;
    StagePlaces places;
    ASSERT_TRUE(parse_check_places(R"({"done":true,"read":300,"total":300,"stages":{
        "D_MN05":[{"key":"chest:D_MN05:3","room":2,"x":-1200.5,"y":0,"z":340,"floor":1},
                  {"key":"freestanding:D_MN05:129","room":4,"x":10,"y":0,"z":20,"floor":0}],
        "F_SP103":[{"key":"poe:F_SP103:7","room":0,"x":1,"y":2,"z":3,"floor":0}]},
        "maps":["D_MN05"]})", &done, places));
    EXPECT_TRUE(done);
    ASSERT_EQ(places.size(), 2u);
    ASSERT_EQ(places["D_MN05"].size(), 2u);
    const CheckPlace& c = places["D_MN05"][0];
    EXPECT_EQ(c.key, "chest:D_MN05:3");
    EXPECT_EQ(c.room, 2);
    EXPECT_FLOAT_EQ(c.x, -1200.5f);
    EXPECT_FLOAT_EQ(c.z, 340.0f);
    EXPECT_EQ(c.floor, 1);
}

TEST(TrackerPlaces, OddTypesDoNotThrow) {
    bool done = false;
    StagePlaces places;
    ASSERT_TRUE(parse_check_places(R"({"done":true,"stages":{"X":[
        {"key":"chest:X:1","room":null,"x":"far","z":5,"floor":null},
        {"nokey":1}, 7, {"key":3}]}})", &done, places));
    ASSERT_EQ(places["X"].size(), 1u);
    EXPECT_EQ(places["X"][0].room, -1);
    EXPECT_FLOAT_EQ(places["X"][0].x, 0.0f);
    EXPECT_FALSE(parse_check_places("not json", &done, places));
    EXPECT_FALSE(parse_check_places("[1,2]", &done, places));
}

TEST(TrackerKeys, Kinds) {
    CheckRef r = parse_check_key("chest:D_MN05:3");
    EXPECT_EQ(r.kind, CheckKind::Chest);
    EXPECT_EQ(r.stage, "D_MN05");
    EXPECT_EQ(r.number, 3);
    r = parse_check_key("freestanding:F_SP103:129");
    EXPECT_EQ(r.kind, CheckKind::Freestanding);
    EXPECT_EQ(r.number, 129);
    r = parse_check_key("poe:F_SP121:12");
    EXPECT_EQ(r.kind, CheckKind::Poe);
    EXPECT_EQ(r.stage, "F_SP121");
}

TEST(TrackerKeys, UnknownOrMalformed) {
    EXPECT_EQ(parse_check_key("Sera Shop Slingshot").kind, CheckKind::Other);
    EXPECT_EQ(parse_check_key("chest:D_MN05").kind, CheckKind::Other);
    EXPECT_EQ(parse_check_key("chest:D_MN05:x").kind, CheckKind::Other);
    EXPECT_EQ(parse_check_key("shop:D_MN05:3").kind, CheckKind::Other);
    EXPECT_EQ(parse_check_key("chest:D_MN05:-1").kind, CheckKind::Other);
}

}  // namespace
