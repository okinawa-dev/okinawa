// tests/ok-mcp-engine-tools-test.cpp
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/render/render_target.hpp"
#include "okinawa/utils/jobs.hpp"
#include "okinawa/utils/logger.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>

namespace {
  bool has(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
  }
  void done(OkJob &job) {
    job.succeed("{\"ok\":1}");
  }
  // Jobs and registry start and end clean even when a REQUIRE fails.
  struct EngineGuard {
    EngineGuard() {
      OkJobs::shutdown();
      OkJobs::reopen();
      OkMcp::clear();
      OkMcp::registerEngineTools();
    }
    ~EngineGuard() {
      OkJobs::shutdown();
      OkJobs::reopen();
      OkMcp::clear();
    }
  };
}  // namespace

TEST_CASE("view_target lists and captures named targets", "[mcp-engine]") {
  TestGLFWContext ctx;
  EngineGuard     guard;
  OkRenderTarget  target;
  REQUIRE(target.resize(8, 4));
  REQUIRE(target.setName("test.view"));
  target.bind();
  glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  target.unbind();

  REQUIRE(has(OkMcp::call("view_target", "{}"), "test.view"));
  std::string shot = OkMcp::call("view_target", "{\"name\":\"test.view\"}");
  REQUIRE(has(shot, "\"type\":\"image\""));
  REQUIRE(has(shot, "8x4"));
  REQUIRE(
      has(OkMcp::call("view_target", "{\"name\":\"test.view\",\"scale\":3}"),
          "shown at 24x12"));
  REQUIRE(
      has(OkMcp::call("view_target", "{\"name\":\"test.view\",\"max_size\":4}"),
          "shown at 4x2"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.view\",\"region\":"
                          "{\"x\":2,\"y\":1,\"width\":4,\"height\":2}}"),
              "shown at 4x2"));
  REQUIRE(has(OkMcp::call("view_target", "{\"name\":\"nope\"}"),
              "no render target named nope"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.view\",\"region\":{\"x\":1}}"),
              "view_target: region needs"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.view\",\"region\":"
                          "{\"x\":-1,\"y\":0,\"width\":2,\"height\":2}}"),
              "view_target: region needs"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.view\",\"region\":"
                          "{\"x\":6,\"y\":0,\"width\":4,\"height\":2}}"),
              "outside"));
  REQUIRE(
      has(OkMcp::call("view_target", "{\"name\":\"test.view\",\"scale\":17}"),
          "view_target: scale"));
  REQUIRE(has(
      OkMcp::call("view_target", "{\"name\":\"test.view\",\"max_size\":-1}"),
      "view_target: max_size"));
}

TEST_CASE("view_target reports a target with no pixels yet", "[mcp-engine]") {
  TestGLFWContext ctx;
  EngineGuard     guard;
  OkRenderTarget  target;
  REQUIRE(target.setName("test.empty"));
  std::string out = OkMcp::call("view_target", "{\"name\":\"test.empty\"}");
  REQUIRE(has(out, "\"isError\":true"));
  REQUIRE(has(out, "view_target: test.empty has no pixels yet"));
}

TEST_CASE("get_log returns recent lines", "[mcp-engine]") {
  EngineGuard guard;
  OkLogger::clearRecent();
  OkLogger::warning("Fit", "camera at its limit");
  std::string out =
      OkMcp::call("get_log", "{\"min_level\":\"warning\",\"count\":5}");
  REQUIRE(has(out, "camera at its limit"));
  REQUIRE(has(out, "Fit"));
}

TEST_CASE("jobs reports jobs", "[mcp-engine]") {
  EngineGuard guard;
  int         id = OkJobs::start("demo", done);
  REQUIRE(OkJobs::wait(id, 2.0));
  std::string idText = std::to_string(id);
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"get\",\"id\":" + idText + "}"),
              "succeeded"));
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"list\"}"), "demo"));
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"get\"}"),
              "jobs: get needs an id"));
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"get\",\"id\":-5}"),
              "jobs: no job -5"));
  REQUIRE(has(OkMcp::call("wait_frames", "{\"frames\":2}"), "frames"));
}
