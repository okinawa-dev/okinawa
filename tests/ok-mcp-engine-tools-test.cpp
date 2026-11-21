// tests/ok-mcp-engine-tools-test.cpp
#include "okinawa/mcp/mcp-image.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/render/render_target.hpp"
#include "okinawa/utils/jobs.hpp"
#include "okinawa/utils/logger.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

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
      OkMcp::resetLoop();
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

TEST_CASE("view_target wants whole numbers in its region", "[mcp-engine]") {
  TestGLFWContext ctx;
  EngineGuard     guard;
  OkRenderTarget  target;
  REQUIRE(target.resize(8, 4));
  REQUIRE(target.setName("test.region"));
  target.bind();
  glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  target.unbind();
  // The same rules, and words, as view_frame's region.
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.region\",\"region\":"
                          "{\"x\":1.5,\"y\":0,\"width\":2,\"height\":2}}"),
              "view_target: region needs a non-negative integer x"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.region\",\"region\":"
                          "{\"x\":0,\"y\":0,\"width\":0,\"height\":2}}"),
              "view_target: region needs a positive integer width"));
  REQUIRE(has(OkMcp::call("view_target",
                          "{\"name\":\"test.region\",\"region\":"
                          "{\"x\":0,\"y\":0,\"width\":2,\"height\":2.5}}"),
              "view_target: region needs a positive integer height"));
  REQUIRE(has(OkMcp::call("view_target", "{\"name\":\"test.region\",\"region\":"
                                         "{\"x\":0,\"y\":0,\"width\":2}}"),
              "view_target: region needs a positive integer height"));
}

TEST_CASE("view_target reads the target on the loop thread", "[mcp-engine]") {
  EngineGuard guard;
  // A loop that has stopped, and whose thread is not this one: the read
  // is refused instead of being made here, where there may be no context.
  OkMcp::setLoopActive(true);
  OkMcp::setLoopActive(false);
  std::string out = OkMcp::call("view_target", "{}");
  OkMcp::resetLoop();
  REQUIRE(has(out, "\"isError\":true"));
  REQUIRE(has(out, "view_target: did not run"));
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
  REQUIRE(has(OkMcp::call("wait_frames", "{\"frames\":2}"),
              "wait_frames: no render loop is running; nothing was waited "
              "for"));
}

namespace {
  void slowJob(OkJob &job) {
    while (!job.isCancelled()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }
}  // namespace

TEST_CASE("jobs cancel and wait with a timeout", "[mcp-engine]") {
  EngineGuard guard;
  int         id     = OkJobs::start("slow", slowJob);
  std::string idText = std::to_string(id);
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"wait\",\"id\":" + idText +
                                      ",\"timeout_seconds\":0.05}"),
              "running"));
  REQUIRE_FALSE(
      has(OkMcp::call("jobs", "{\"action\":\"cancel\",\"id\":" + idText + "}"),
          "isError\":true"));
  REQUIRE(has(OkMcp::call("jobs", "{\"action\":\"wait\",\"id\":" + idText +
                                      ",\"timeout_seconds\":2}"),
              "cancelled"));
}

TEST_CASE("get_log filters by type and clamps count", "[mcp-engine]") {
  EngineGuard guard;
  OkLogger::clearRecent();
  OkLogger::warning("TypeA", "first line");
  OkLogger::warning("TypeB", "second line");
  std::string out = OkMcp::call("get_log", "{\"type\":\"TypeA\"}");
  REQUIRE(has(out, "first line"));
  REQUIRE_FALSE(has(out, "second line"));
  out = OkMcp::call("get_log", "{\"count\":0}");
  REQUIRE(has(out, "second line"));
  REQUIRE_FALSE(has(out, "first line"));
}

TEST_CASE("view_target caps the output size and checks pixels",
          "[mcp-engine]") {
  TestGLFWContext ctx;
  EngineGuard     guard;
  OkRenderTarget  big;
  REQUIRE(big.resize(1100, 1100));
  REQUIRE(big.setName("test.big"));
  big.bind();
  glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  big.unbind();
  REQUIRE(
      has(OkMcp::call("view_target", "{\"name\":\"test.big\",\"scale\":16}"),
          "too large (limit 16 Mpx)"));
  std::string shot = OkMcp::call(
      "view_target", "{\"name\":\"test.big\",\"scale\":16,\"max_size\":800}");
  REQUIRE(has(shot, "shown at 800x800"));

  // Pixel content: decode the PNG's source through readPixels of a small one.
  OkRenderTarget small;
  REQUIRE(small.resize(4, 4));
  small.bind();
  glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  small.unbind();
  std::vector<unsigned char> px;
  REQUIRE(small.readPixels(px));
  REQUIRE(px[0] == 0);
  REQUIRE(px[1] == 255);
  REQUIRE(px[2] == 0);
  std::vector<unsigned char> cut;
  std::vector<unsigned char> big2;
  REQUIRE(OkMcpImage::crop(px, 4, 4, 1, 1, 2, 2, cut));
  OkMcpImage::enlarge(cut, 2, 2, 3, big2);
  REQUIRE(big2.size() == 6u * 6u * 4u);
  REQUIRE(big2[1] == 255);
}
