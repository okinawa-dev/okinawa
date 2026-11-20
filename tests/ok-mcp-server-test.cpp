// tests/ok-mcp-server-test.cpp
#include "okinawa/mcp/mcp-config.hpp"
#ifdef OKINAWA_WITH_MCP

#include "okinawa/mcp/mcp-server.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/utils/logger.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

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
} // namespace

TEST_CASE("A server reports a port it cannot bind", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer first(TEST_PORT);
  if (!first.start()) {
    SKIP("port " << TEST_PORT << " is used by something else here");
  }
  OkMcpServer second(TEST_PORT);
  REQUIRE_FALSE(second.start());
  // The failed start leaves the running one serving.
  REQUIRE(OkMcp::hasTool("view_frame"));
  first.stop();
}

TEST_CASE("Starting registers the built-in and engine tools", "[mcp-server]") {
  RegistryGuard guard;
  OkMcpServer server(TEST_PORT + 1);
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
  OkMcpServer server(TEST_PORT + 1);
  if (!server.start()) {
    SKIP("port " << (TEST_PORT + 1) << " is used by something else here");
  }
  server.stop();
  // The loop has stopped and this is not its thread: the registry refuses
  // the work instead of running it here, with no engine behind it.
  std::string out = OkMcp::call("console", "");
  REQUIRE(has(out, "\"isError\":true"));
  REQUIRE(has(out, "console: did not run"));
}

#endif // OKINAWA_WITH_MCP
