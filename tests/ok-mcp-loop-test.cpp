// tests/ok-mcp-loop-test.cpp
#include "okinawa/mcp/mcp-internal.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <thread>

namespace {
  std::atomic<int> runs(0);
  std::atomic<int> otherRuns(0);

  void countRun() {
    runs++;
  }

  OkMcpResult loopTool(const OkMcpArgs & /*args*/) {
    runs++;
    OkMcpResult r;
    r.addText("ran");
    return r;
  }

  OkMcpResult otherTool(const OkMcpArgs & /*args*/) {
    otherRuns++;
    OkMcpResult r;
    r.addText("other");
    return r;
  }

  const char *const EMPTY = "{\"type\":\"object\",\"properties\":{}}";

  // Waits until `count` calls sit in the loop queue, or two seconds.
  bool waitQueued(size_t count) {
    for (int i = 0; i < 2000; i++) {
      if (okMcpLoopPending() >= count) {
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
  }
}  // namespace

TEST_CASE("Without a draining loop, work runs inline", "[mcp-loop]") {
  OkMcp::setLoopActive(false);
  runs = 0;
  REQUIRE(OkMcp::runOnLoop(countRun, 0.1));
  REQUIRE(runs == 1);
}

TEST_CASE("Work that times out before it starts never runs", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  runs = 0;
  // No drain happens during the wait: the work is cancelled.
  REQUIRE_FALSE(OkMcp::runOnLoop(countRun, 0.05));
  OkMcp::drainLoop();  // the late frame finds it cancelled
  REQUIRE(runs == 0);
  OkMcp::setLoopActive(false);
}

TEST_CASE("Work queued while the loop drains runs once", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  runs = 0;
  std::atomic<bool> stop(false);
  std::thread       loop([&stop]() {
    while (!stop) {
      OkMcp::drainLoop();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  });
  REQUIRE(OkMcp::runOnLoop(countRun, 2.0));
  REQUIRE(runs == 1);

  SECTION("A LOOP tool dispatched over the queue answers") {
    OkMcp::clear();
    REQUIRE(OkMcp::registerTool("tick", "Counts.", EMPTY, loopTool));
    REQUIRE(OkMcp::dispatch("tick", "{}").find("ran") != std::string::npos);
    OkMcp::clear();
  }
  SECTION("Frames are counted and waited for") {
    unsigned long before = OkMcp::frameCount();
    REQUIRE(OkMcp::waitFrames(3, 2.0));
    REQUIRE(OkMcp::frameCount() >= before + 3);
  }
  stop = true;
  loop.join();
  OkMcp::setLoopActive(false);
}

TEST_CASE("Waiting for frames that never come times out", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  REQUIRE_FALSE(OkMcp::waitFrames(1, 0.05));
  OkMcp::setLoopActive(false);
}

TEST_CASE("A queued call of a tool unregistered before it ran does not run",
          "[mcp-loop]") {
  OkMcp::clear();
  OkMcp::setLoopActive(true);
  runs      = 0;
  otherRuns = 0;
  REQUIRE(OkMcp::registerTool("tick", "Counts.", EMPTY, loopTool));

  bool reRegister = false;
  SECTION("Unregistered") {
    reRegister = false;
  }
  SECTION("Unregistered and registered again under the same name") {
    reRegister = true;
  }

  // runOnLoop blocks its caller, so the call is dispatched from a thread
  // of its own while this one plays the loop.
  std::string answer;
  std::thread caller([&answer]() { answer = OkMcp::dispatch("tick", "{}"); });
  REQUIRE(waitQueued(1));
  REQUIRE(OkMcp::unregisterTool("tick"));
  if (reRegister) {
    REQUIRE(OkMcp::registerTool("tick", "Other.", EMPTY, otherTool));
  }
  OkMcp::drainLoop();
  caller.join();

  REQUIRE(runs == 0);
  REQUIRE(otherRuns == 0);
  REQUIRE(answer.find("tick: the tool was unregistered before it ran") !=
          std::string::npos);
  REQUIRE(answer.find("\"isError\":true") != std::string::npos);
  OkMcp::clear();
  OkMcp::setLoopActive(false);
}

TEST_CASE("Calls and listings survive tools coming and going", "[mcp-loop]") {
  OkMcp::clear();
  OkMcp::setLoopActive(false);
  std::atomic<bool> stop(false);
  std::atomic<int>  answers(0);
  std::thread       reader([&stop, &answers]() {
    do {
      std::string called = OkMcp::call("churn", "{}");
      std::string listed = OkMcp::toolsListJson();
      if (!called.empty() && !listed.empty()) {
        answers++;
      }
    } while (!stop);
  });
  for (int i = 0; i < 200; i++) {
    REQUIRE(OkMcp::registerTool("churn", "Comes and goes.", EMPTY, loopTool));
    std::this_thread::yield();
    REQUIRE(OkMcp::unregisterTool("churn"));
  }
  stop = true;
  reader.join();
  REQUIRE(answers > 0);
  OkMcp::clear();
}
