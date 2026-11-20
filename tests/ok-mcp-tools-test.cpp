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
        "boom", "Throws.", "{\"type\":\"object\",\"properties\":{}}", throws));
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

#include "okinawa/mcp/mcp-internal.hpp"

namespace {
  OkMcpResult noop(const OkMcpArgs & /*args*/) {
    OkMcpResult r;
    r.addText("ok");
    return r;
  }

  OkMcpResult throwsOther(const OkMcpArgs & /*args*/) {
    throw 42;
  }

  nlohmann::json rawEcho(const nlohmann::json &args) {
    nlohmann::json out;
    out["content"] = nlohmann::json::array();
    nlohmann::json one;
    one["type"] = "text";
    one["text"] = "raw " + args.dump();
    out["content"].push_back(one);
    out["isError"] = false;
    return out;
  }

  std::string badState() {
    return "not json";
  }

  std::string throwingState() {
    throw std::runtime_error("no window");
  }

  std::string throwingStateOther() {
    throw 7;
  }

  const char *const EMPTY_SCHEMA = "{\"type\":\"object\",\"properties\":{}}";
}  // namespace

TEST_CASE("Arguments copy independently", "[mcp-tools]") {
  OkMcp::clear();
  OkMcpArgs a("{\"n\":1}");
  OkMcpArgs b(a);
  OkMcpArgs c("{\"n\":3}");
  c               = a;
  OkMcpArgs &same = c;
  c               = same;
  REQUIRE(b.getInt("n", 0) == 1);
  REQUIRE(c.getInt("n", 0) == 1);
  OkMcpArgs d("{\"n\":9}");
  a = d;
  REQUIRE(a.getInt("n", 0) == 9);
  REQUIRE(b.getInt("n", 0) == 1);
  REQUIRE(c.getInt("n", 0) == 1);
}

TEST_CASE("Arguments that are not an object are empty", "[mcp-tools]") {
  OkMcp::clear();
  OkMcpArgs list("[1]");
  OkMcpArgs junk("garbage");
  REQUIRE(list.text() == "{}");
  REQUIRE(junk.text() == "{}");
}

TEST_CASE("Numbers are read without overflow", "[mcp-tools]") {
  OkMcp::clear();
  OkMcpArgs a("{\"f\":1.5,\"big\":1e20,\"wide\":3000000000,"
              "\"i\":7,\"neg\":-3000000000}");
  REQUIRE(a.getInt("f", 99) == 1);
  REQUIRE(a.getInt("big", 99) == 99);
  REQUIRE(a.getInt("wide", 99) == 99);
  REQUIRE(a.getInt("neg", 99) == 99);
  REQUIRE(a.getInt("i", 99) == 7);
  REQUIRE(a.getNumber("i", 0.0) == 7.0);
}

TEST_CASE("A string list skips what is not a string", "[mcp-tools]") {
  OkMcp::clear();
  OkMcpArgs                a("{\"tags\":[\"a\",2,\"b\",null]}");
  std::vector<std::string> tags = a.getStringList("tags");
  REQUIRE(tags.size() == 2);
  REQUIRE(tags[0] == "a");
  REQUIRE(tags[1] == "b");
}

TEST_CASE("Raw tools round trip through call", "[mcp-tools]") {
  OkMcp::clear();
  nlohmann::json schema = nlohmann::json::parse(
      "{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\"}}}");
  REQUIRE(
      okMcpRegisterRawTool("raw", "Raw.", schema, rawEcho, OkMcpThread::LOOP));
  REQUIRE_FALSE(
      okMcpRegisterRawTool("raw", "Raw.", schema, rawEcho, OkMcpThread::LOOP));
  std::string out = OkMcp::call("raw", "{\"x\":2}");
  REQUIRE(out.find("raw {\\\"x\\\":2}") != std::string::npos);
  OkMcp::clear();
}

TEST_CASE("Malformed registrations are refused", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE_FALSE(OkMcp::registerTool("a", "d", EMPTY_SCHEMA, OkMcpHandler()));
  REQUIRE_FALSE(OkMcp::registerTool("", "d", EMPTY_SCHEMA, noop));
  REQUIRE_FALSE(OkMcp::registerTool("a", "d", "{nope", noop));
  REQUIRE_FALSE(OkMcp::registerTool("a", "d", "{\"type\":\"object\"}", noop));
  REQUIRE_FALSE(
      OkMcp::registerTool("a", "d", "{\"properties\":{\"x\":3}}", noop));
  REQUIRE_FALSE(OkMcp::registerTool(
      "a", "d", "{\"properties\":{\"x\":{}},\"required\":[\"y\"]}", noop));
  REQUIRE_FALSE(OkMcp::registerTool(
      "a", "d", "{\"properties\":{\"x\":{}},\"required\":[1]}", noop));
  REQUIRE_FALSE(OkMcp::registerTool(
      "a", "d", "{\"properties\":{\"x\":{}},\"required\":\"x\"}", noop));
  nlohmann::json bad =
      nlohmann::json::parse("{\"properties\":{\"x\":{}},\"required\":[null]}");
  REQUIRE_FALSE(
      okMcpRegisterRawTool("r", "d", bad, rawEcho, OkMcpThread::LOOP));
  REQUIRE(OkMcp::toolNames().empty());
  OkMcp::clear();
}

TEST_CASE("Open schemas accept extra arguments", "[mcp-tools]") {
  OkMcp::clear();
  const char *open =
      "{\"properties\":{\"a\":{}},\"additionalProperties\":true}";
  REQUIRE(OkMcp::validate(open, "{\"a\":1,\"zzz\":2}") == "");
  REQUIRE(OkMcp::validate(SCHEMA, "{\"name\":\"a\",\"zzz\":2}") != "");
  OkMcp::clear();
}

TEST_CASE("Empty, null and non-object arguments", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE(OkMcp::registerTool("noop", "Nothing.", EMPTY_SCHEMA, noop));
  REQUIRE(OkMcp::call("noop", "").find("\"isError\":false") !=
          std::string::npos);
  REQUIRE(OkMcp::call("noop", "null").find("\"isError\":false") !=
          std::string::npos);
  REQUIRE(OkMcp::call("noop", "[1]")
              .find("noop: arguments must be a JSON object") !=
          std::string::npos);
  REQUIRE(
      OkMcp::call("noop", "42").find("noop: arguments must be a JSON object") !=
      std::string::npos);
  REQUIRE(OkMcp::call("noop", "{oops").find("noop: arguments are not JSON") !=
          std::string::npos);
  REQUIRE(OkMcp::validate(EMPTY_SCHEMA, "") == "");
  REQUIRE(OkMcp::validate(EMPTY_SCHEMA, "null") == "");
  REQUIRE(OkMcp::validate(EMPTY_SCHEMA, "[1]") ==
          "arguments must be a JSON object");
  REQUIRE(OkMcp::validate(EMPTY_SCHEMA, "garbage") == "arguments are not JSON");
  OkMcp::clear();
}

TEST_CASE("A handler throwing anything is contained", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE(
      OkMcp::registerTool("odd", "Throws an int.", EMPTY_SCHEMA, throwsOther));
  REQUIRE(OkMcp::call("odd", "{}").find("odd: unknown exception") !=
          std::string::npos);
  OkMcp::clear();
}

TEST_CASE("A bad state provider only spoils its own section", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE(OkMcp::registerState("good", state));
  REQUIRE(OkMcp::registerState("bad", badState));
  REQUIRE(OkMcp::registerState("boom", throwingState));
  REQUIRE(OkMcp::registerState("odd", throwingStateOther));
  nlohmann::json out = nlohmann::json::parse(OkMcp::stateJson());
  REQUIRE(out["good"]["open"] == true);
  REQUIRE(out["bad"].contains("error"));
  REQUIRE(out["boom"]["error"] == "no window");
  REQUIRE(out["odd"].contains("error"));
  OkMcp::clear();
}

TEST_CASE("State sections can be refused and removed", "[mcp-tools]") {
  OkMcp::clear();
  REQUIRE_FALSE(OkMcp::registerState("", state));
  REQUIRE_FALSE(OkMcp::registerState("empty", OkMcpStateProvider()));
  REQUIRE(OkMcp::registerState("project", state));
  REQUIRE_FALSE(OkMcp::registerState("project", state));
  REQUIRE(OkMcp::unregisterState("project"));
  REQUIRE_FALSE(OkMcp::unregisterState("project"));
  REQUIRE(OkMcp::stateJson() == "{}");
  OkMcp::clear();
}

TEST_CASE("A bad schema is named for what is wrong with it", "[mcp-tools]") {
  REQUIRE(OkMcp::validate("not json", "{}") == "schema is not JSON");
  REQUIRE(OkMcp::validate("[]", "{}") == "schema is not a JSON object");
  REQUIRE(OkMcp::validate("{\"type\":\"object\"}", "{}") ==
          "schema has no object \"properties\"");
  REQUIRE(OkMcp::validate("{\"properties\":{\"x\":3}}", "{}") ==
          "schema property x is not an object (property values must be "
          "objects)");
  REQUIRE(OkMcp::validate("{\"properties\":{},\"required\":\"x\"}", "{}") ==
          "schema \"required\" is not an array of strings");
  REQUIRE(OkMcp::validate("{\"properties\":{},\"required\":[1]}", "{}") ==
          "schema \"required\" is not an array of strings");
  REQUIRE(OkMcp::validate("{\"properties\":{\"x\":{}},\"required\":[\"x\","
                          "\"y\"]}",
                          "{}") == "schema required names undeclared y");
}
