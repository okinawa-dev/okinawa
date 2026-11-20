// tests/ok-mcp-tools-test.cpp
#include "okinawa/mcp/mcp-tools.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

TEST_CASE("Arguments are read by type", "[mcp-tools]") {
  OkMcpArgs a("{\"name\":\"front\",\"size\":512,\"ratio\":0.5,"
              "\"on\":true,\"tags\":[\"a\",\"b\"],\"box\":{\"x\":1}}");
  REQUIRE(a.has("name"));
  REQUIRE_FALSE(a.has("missing"));
  REQUIRE(a.getString("name", "") == "front");
  REQUIRE(a.getInt("size", 0) == 512);
  REQUIRE(a.getNumber("ratio", 0.0) == 0.5);
  REQUIRE(a.getBool("on", false));
  REQUIRE(a.getStringList("tags") == std::vector<std::string>({"a", "b"}));
  REQUIRE(a.getJson("box") == "{\"x\":1}");
  SECTION("A missing or mistyped value gives the fallback") {
    REQUIRE(a.getString("missing", "dflt") == "dflt");
    REQUIRE(a.getInt("name", 7) == 7);
    REQUIRE(a.getJson("missing") == "");
  }
  SECTION("Empty text is no arguments") {
    OkMcpArgs none("");
    REQUIRE_FALSE(none.has("name"));
  }
}

TEST_CASE("A result carries text, JSON, images and errors", "[mcp-tools]") {
  OkMcpResult r;
  r.addText("hello");
  r.addJson("{\"a\":1}");
  std::vector<unsigned char> red(4, 255);
  r.addImageRgba(red, 1, 1);
  std::string out = r.toJsonText();
  REQUIRE(out.find("\"isError\":false") != std::string::npos);
  REQUIRE(out.find("\"text\":\"hello\"") != std::string::npos);
  REQUIRE(out.find("\"type\":\"image\"") != std::string::npos);
  REQUIRE(out.find("image/png") != std::string::npos);
  SECTION("An error says so and keeps its message") {
    OkMcpResult e;
    e.setError("no such view: side");
    REQUIRE(e.isError());
    REQUIRE(e.toJsonText().find("no such view: side") != std::string::npos);
    REQUIRE(e.toJsonText().find("\"isError\":true") != std::string::npos);
  }
}
