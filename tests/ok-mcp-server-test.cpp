// tests/ok-mcp-server-test.cpp
#include "okinawa/mcp/mcp-config.hpp"
#ifdef OKINAWA_WITH_MCP

#include "okinawa/avatar/avatar.hpp"
#include "okinawa/avatar/controllers/ground_controller.hpp"
#include "okinawa/core/camera.hpp"
#include "okinawa/core/core.hpp"
#include "okinawa/mcp/mcp-server.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/utils/logger.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using nlohmann::json;

namespace {
  // Away from the 8765 an app may be using. A port something else on this
  // machine already holds skips the test instead of failing it.
  const int TEST_PORT = 18765;

  const char *const BUILTINS[] = {"view_frame",
                                  "screenshot",
                                  "press_key",
                                  "mouse",
                                  "press_keys",
                                  "view",
                                  "set_item_visible",
                                  "get_performance",
                                  "config",
                                  "console",
                                  "quit",
                                  "input",
                                  "get_state"};

  bool has(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
  }

  // The registry starts and ends clean even when a REQUIRE fails.
  struct RegistryGuard {
    RegistryGuard() {
      OkMcp::resetLoop();
      OkMcp::clear();
    }
    ~RegistryGuard() {
      OkMcp::resetLoop();
      OkMcp::clear();
    }
  };
}  // namespace

TEST_CASE("A server reports a port it cannot bind", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   first(TEST_PORT);
  if (!first.start()) {
    SKIP("port " << TEST_PORT << " is used by something else here");
  }
  OkMcpServer second(TEST_PORT);
  REQUIRE_FALSE(second.start());
  // The reason is told apart: another server holds this port.
  REQUIRE(second.startError() ==
          "port " + std::to_string(TEST_PORT) + " is in use");
  REQUIRE(first.startError().empty());
  // The failed start leaves the running one serving.
  REQUIRE(OkMcp::hasTool("view_frame"));
  first.stop();
}

TEST_CASE("A port that cannot be listened on is not called in use",
          "[mcp-server]") {
  RegistryGuard guard;
  // No such TCP port: nothing holds it, it just cannot be listened on.
  OkMcpServer server(70000);
  REQUIRE_FALSE(server.start());
  REQUIRE(server.startError() == "could not listen on port 70000");
}

TEST_CASE("Starting registers the built-in and engine tools", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  size_t count = sizeof(BUILTINS) / sizeof(BUILTINS[0]);
  for (size_t i = 0; i < count; i++) {
    INFO(BUILTINS[i]);
    REQUIRE(OkMcp::hasTool(BUILTINS[i]));
  }
  REQUIRE(OkMcp::hasTool("view_target"));
  REQUIRE(OkMcp::hasTool("get_log"));
  REQUIRE(OkMcp::hasTool("jobs"));
  REQUIRE(OkMcp::hasTool("wait_frames"));

  SECTION("press_key refuses an unknown modifier before doing anything") {
    std::string out =
        OkMcp::call("press_key", "{\"key\":\"s\",\"modifiers\":[\"hyper\"]}");
    REQUIRE(has(out, "modifiers[0] must be one of"));
  }
  SECTION("a built-in still refuses an argument it does not have") {
    std::string out = OkMcp::call("console", "{\"lines\":\"help\"}");
    REQUIRE(has(out, "no such argument: lines"));
    REQUIRE(has(out, "\"isError\":true"));
  }
  SECTION("view_frame checks its region and size before capturing") {
    std::string partial =
        OkMcp::call("view_frame", "{\"region\":{\"x\":0,\"y\":0}}");
    REQUIRE(has(partial, "region needs a positive integer width"));
    std::string negative =
        OkMcp::call("view_frame",
                    "{\"region\":{\"x\":-1,\"y\":0,\"width\":4,\"height\":4}}");
    REQUIRE(has(negative, "region needs a non-negative integer x"));
    std::string empty =
        OkMcp::call("view_frame",
                    "{\"region\":{\"x\":0,\"y\":0,\"width\":0,\"height\":4}}");
    REQUIRE(has(empty, "region needs a positive integer width"));
    std::string flat =
        OkMcp::call("view_frame",
                    "{\"region\":{\"x\":0,\"y\":0,\"width\":4,\"height\":0}}");
    REQUIRE(has(flat, "region needs a positive integer height"));
    std::string size = OkMcp::call("view_frame", "{\"max_size\":-3}");
    REQUIRE(has(size, "max_size must be 0 or more"));
  }
  SECTION("press_key names a key it does not know") {
    std::string out = OkMcp::call("press_key", "{\"key\":\"nokey\"}");
    REQUIRE(has(out, "press_key: unknown key: nokey"));
  }
  server.stop();
}

TEST_CASE("A built-in the application already took is kept and warned about",
          "[mcp-server]") {
  RegistryGuard guard;
  REQUIRE(OkMcp::registerTool("screenshot", "The application's own screenshot.",
                              "{\"type\":\"object\",\"properties\":{}}",
                              [](const OkMcpArgs &) {
                                OkMcpResult r;
                                r.addText("app screenshot");
                                return r;
                              }));
  OkMcpServer server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  REQUIRE(has(OkMcp::call("screenshot", ""), "app screenshot"));
  std::vector<OkLogEntry> lines =
      OkLogger::recent(OkLogger::RECENT_LINES, LogLevel::Warning, "MCP");
  bool warned = false;
  for (size_t i = 0; i < lines.size(); i++) {
    if (has(lines[i].message, "already registered a tool named screenshot")) {
      warned = true;
    }
  }
  REQUIRE(warned);
  server.stop();
}

TEST_CASE("A stopped server's built-ins run nothing", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  server.stop();
  // The loop is the engine's and was never touched (it is never activated
  // here, so loop work would run inline on this thread): the built-in
  // refuses on its own instead of running here, with no engine behind it.
  std::string out = OkMcp::call("console", "");
  REQUIRE(has(out, "\"isError\":true"));
  REQUIRE(has(out, "console: did not run: the MCP server has stopped"));
  // get_state too: a state it could not read is an error, not a report.
  out = OkMcp::call("get_state", "");
  REQUIRE(has(out, "\"isError\":true"));
  REQUIRE(has(out, "get_state: did not run: the MCP server has stopped"));
}

TEST_CASE("Keys pressed with no input to take them are an error",
          "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  // No engine here, so OkCore has no input; the loop work runs inline.
  std::string one = OkMcp::call("press_key", R"({"key":"w","duration_ms":1})");
  std::string many =
      OkMcp::call("press_keys", R"({"keys":["w"],"duration_ms":1})");
  server.stop();
  REQUIRE(has(one, "\"isError\":true"));
  REQUIRE(has(one, "press_key: no input to press keys on"));
  REQUIRE(has(many, "press_keys: no input to press keys on"));
}

TEST_CASE("view places an attached avatar in the world and round-trips",
          "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  // No engine: the loop work runs inline. A camera so there is an active
  // one, and an avatar whose body rides on a moved, turned parent.
  OkCore::clearCameras();
  OkCore::addCamera(new OkCamera("view-camera", 800, 600));
  OkCamera rig("view-rig", 800, 600);
  rig.setPosition(20.0f, 1.0f, -5.0f);
  rig.setRotation(0.0f, 0.9f, 0.2f);
  OkCamera body("view-body", 800, 600);
  body.attachTo(&rig);
  body.setPosition(1.0f, 2.0f, 3.0f);
  OkAvatar *avatar = new OkAvatar(&body, new OkGroundController());
  OkCore::setActiveAvatar(avatar);
  OkPoint before = body.getPosition();

  json moved = json::parse(
      json::parse(OkMcp::call("view", R"({"x":4})"))["content"][0]["text"]
          .get<std::string>());
  OkPoint after = body.getPosition();
  // Omitted axes keep their world value; the one given is a world one.
  bool placed = std::fabs(after.x() - 4.0f) < 1e-3f &&
                std::fabs(after.y() - before.y()) < 1e-3f &&
                std::fabs(after.z() - before.z()) < 1e-3f;
  // What it reports is where the avatar is: passed back, nothing moves.
  bool reported = std::fabs(moved["x"].get<float>() - after.x()) < 1e-3f &&
                  std::fabs(moved["y"].get<float>() - after.y()) < 1e-3f &&
                  std::fabs(moved["z"].get<float>() - after.z()) < 1e-3f;
  json same;
  same["x"] = moved["x"];
  same["y"] = moved["y"];
  same["z"] = moved["z"];
  OkMcp::call("view", same.dump());
  OkPoint again  = body.getPosition();
  bool    stayed = std::fabs(again.x() - after.x()) < 1e-3f &&
                   std::fabs(again.y() - after.y()) < 1e-3f &&
                   std::fabs(again.z() - after.z()) < 1e-3f;

  OkCore::setActiveAvatar(nullptr);
  delete avatar;
  body.detachFromParent();
  OkCore::clearCameras();
  server.stop();
  REQUIRE(placed);
  REQUIRE(reported);
  REQUIRE(stayed);
}

namespace {
  // One JSON-RPC POST to the server; status 0 when nothing answered.
  int post(httplib::Client &client, const std::string &body,
           std::string &answer) {
    httplib::Result res = client.Post("/mcp", body, "application/json");
    if (!res) {
      return 0;
    }
    answer = res->body;
    return res->status;
  }
}  // namespace

TEST_CASE("A round trip over HTTP lists and calls tools", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer   server(TEST_PORT + 2);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 2) << " is used by something else here");
  }
  httplib::Client client("127.0.0.1", TEST_PORT + 2);
  std::string     answer;

  SECTION("tools/list carries the built-ins and the engine tools") {
    REQUIRE(post(client,
                 "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}",
                 answer) == 200);
    json        reply = json::parse(answer);
    const json &tools = reply["result"]["tools"];
    REQUIRE(tools.is_array());
    bool frame = false;
    bool log   = false;
    for (size_t i = 0; i < tools.size(); i++) {
      frame = frame || tools[i]["name"] == "view_frame";
      log   = log || tools[i]["name"] == "get_log";
    }
    REQUIRE(frame);
    REQUIRE(log);
  }
  SECTION("tools/call runs a request-thread tool") {
    // get_log runs on the request thread: no frame needs to be drawn.
    REQUIRE(post(client,
                 "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\","
                 "\"params\":{\"name\":\"get_log\",\"arguments\":{}}}",
                 answer) == 200);
    json reply = json::parse(answer);
    REQUIRE(reply["id"] == 2);
    REQUIRE(reply["result"]["isError"] == false);
    REQUIRE(reply["result"]["content"].is_array());
    REQUIRE(reply["result"]["content"].size() >= 1);
  }
  SECTION("an unknown tool is a tool error") {
    REQUIRE(post(client,
                 "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
                 "\"params\":{\"name\":\"no_such_tool\"}}",
                 answer) == 200);
    json reply = json::parse(answer);
    REQUIRE(reply["result"]["isError"] == true);
    REQUIRE(has(reply["result"].dump(), "unknown tool: no_such_tool"));
  }
  SECTION("a notification is acknowledged and not answered") {
    REQUIRE(post(client,
                 "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/"
                 "initialized\"}",
                 answer) == 202);
    REQUIRE(answer.empty());
  }
  SECTION("a body that is not JSON is a parse error") {
    REQUIRE(post(client, "this is not json", answer) == 200);
    json reply = json::parse(answer);
    REQUIRE(reply["error"]["code"] == -32700);
  }
  server.stop();
}

#endif  // OKINAWA_WITH_MCP
