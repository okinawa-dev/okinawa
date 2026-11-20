// tests/ok-mcp-tools-test.cpp
#include "okinawa/mcp/mcp-tools.hpp"
#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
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

namespace {
  const char *const SCHEMA =
      "{\"type\":\"object\",\"properties\":{"
      "\"name\":{\"type\":\"string\"},"
      "\"count\":{\"type\":\"integer\"},"
      "\"mode\":{\"type\":\"string\",\"enum\":[\"fast\",\"slow\"]},"
      "\"tags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}},"
      "\"required\":[\"name\"],\"additionalProperties\":false}";

  OkMcpResult echo(const OkMcpArgs &args) {
    OkMcpResult r;
    r.addText("hi " + args.getString("name", "?"));
    return r;
  }

  OkMcpResult throws(const OkMcpArgs & /*args*/) {
    throw std::runtime_error("disk full");
  }

  std::string state() {
    return "{\"open\":true}";
  }
}  // namespace

TEST_CASE("Arguments are checked against the schema", "[mcp-tools]") {
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\"}") == "");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\",\"nmae\":1}") ==
          "no such argument: nmae. It takes: count, mode, name, tags");
  REQUIRE(OkMcp::validate(SCHEMA, "{}") == "missing argument: name");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":3}") == "name must be a string");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\",\"count\":1.5}") ==
          "count must be an integer");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\",\"mode\":\"medium\"}") ==
          "mode must be one of: fast, slow");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\",\"tags\":[\"x\",2]}") ==
          "tags[1] must be a string");
  REQUIRE(OkMcp::validate(SCHEMA, "not json") == "arguments are not JSON");
}

TEST_CASE("Tools are registered, listed and called", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE(OkMcp::registerTool("echo", "Says hi.", SCHEMA, echo));
  REQUIRE_FALSE(OkMcp::registerTool("echo", "Again.", SCHEMA, echo));
  REQUIRE_FALSE(OkMcp::registerTool("bad", "Bad schema.", "[]", echo));
  REQUIRE(OkMcp::hasTool("echo"));
  REQUIRE(OkMcp::toolsListJson().find("\"name\":\"echo\"") !=
          std::string::npos);

  std::string ok = OkMcp::call("echo", "{\"name\":\"Ana\"}");
  REQUIRE(ok.find("hi Ana") != std::string::npos);
  REQUIRE(ok.find("\"isError\":false") != std::string::npos);

  std::string bad = OkMcp::call("echo", "{\"nmae\":\"Ana\"}");
  REQUIRE(bad.find("echo: no such argument: nmae") != std::string::npos);
  REQUIRE(bad.find("\"isError\":true") != std::string::npos);

  REQUIRE(OkMcp::call("nope", "{}").find("unknown tool: nope") !=
          std::string::npos);

  SECTION("An exception keeps its message") {
    REQUIRE(OkMcp::registerTool(
        "boom", "Throws.",
        "{\"type\":\"object\",\"properties\":{}}", throws));
    REQUIRE(OkMcp::call("boom", "{}").find("boom: disk full") !=
            std::string::npos);
  }
  SECTION("Unregistering removes it") {
    REQUIRE(OkMcp::unregisterTool("echo"));
    REQUIRE_FALSE(OkMcp::hasTool("echo"));
  }
  OkMcp::clear();
}

TEST_CASE("Applications add sections to get_state", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE(OkMcp::registerState("project", state));
  REQUIRE_FALSE(OkMcp::registerState("window", state));
  REQUIRE(OkMcp::stateJson() == "{\"project\":{\"open\":true}}");
  OkMcp::clear();
}
