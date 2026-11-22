// tests/ok-mcp-loop-test.cpp
#include "okinawa/mcp/mcp-internal.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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

  // Waits until `count` threads wait in waitFrames, or two seconds.
  bool waitFrameWaiters(int count) {
    for (int i = 0; i < 2000; i++) {
      if (okMcpFrameWaiters() >= count) {
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
  }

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
  OkMcp::resetLoop();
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
  OkMcp::resetLoop();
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
  OkMcp::resetLoop();
}

TEST_CASE("Waiting for frames that never come times out", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  REQUIRE_FALSE(OkMcp::waitFrames(1, 0.05));
  OkMcp::resetLoop();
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
  // Nothing is asserted until the caller is joined.
  std::string answer;
  std::thread caller([&answer]() { answer = OkMcp::dispatch("tick", "{}"); });
  bool        queued       = waitQueued(1);
  bool        unregistered = OkMcp::unregisterTool("tick");
  bool        registered   = true;
  if (reRegister) {
    registered = OkMcp::registerTool("tick", "Other.", EMPTY, otherTool);
  }
  OkMcp::drainLoop();
  caller.join();

  REQUIRE(queued);
  REQUIRE(unregistered);
  REQUIRE(registered);
  REQUIRE(runs == 0);
  REQUIRE(otherRuns == 0);
  REQUIRE(answer.find("tick: the tool was unregistered before it ran") !=
          std::string::npos);
  REQUIRE(answer.find("\"isError\":true") != std::string::npos);
  OkMcp::clear();
  OkMcp::resetLoop();
}

// A crash and TSan target: it asserts nothing about the answers by design,
// only that calls and listings racing registrations neither crash nor
// deadlock.
TEST_CASE("Calls and listings survive tools coming and going", "[mcp-loop]") {
  OkMcp::clear();
  OkMcp::resetLoop();
  std::atomic<bool> stop(false);
  std::thread       reader([&stop]() {
    do {
      OkMcp::call("churn", "{}");
      OkMcp::toolsListJson();
    } while (!stop);
  });
  int               refused = 0;
  for (int i = 0; i < 200; i++) {
    if (!OkMcp::registerTool("churn", "Comes and goes.", EMPTY, loopTool)) {
      refused++;
    }
    std::this_thread::yield();
    if (!OkMcp::unregisterTool("churn")) {
      refused++;
    }
  }
  stop = true;
  reader.join();
  OkMcp::clear();
  REQUIRE(refused == 0);
}

namespace {
  void throwBoom() {
    throw std::runtime_error("boom");
  }

  // "ran", or one of the errors a call may meet while its tool comes and
  // goes. Never a timeout: the loop drains all along.
  bool expectedChurnAnswer(const std::string &answer) {
    return answer.find("\"ran\"") != std::string::npos ||
           answer.find("unknown tool: churn") != std::string::npos ||
           answer.find("churn: the tool was unregistered before it ran") !=
               std::string::npos;
  }
}  // namespace

TEST_CASE("Work that throws reaches its caller on either path", "[mcp-loop]") {
  OkMcp::resetLoop();
  bool inlineThrew = false;
  try {
    OkMcp::runOnLoop(throwBoom, 0.1);
  } catch (const std::runtime_error &e) {
    inlineThrew = std::string(e.what()) == "boom";
  }
  REQUIRE(inlineThrew);

  OkMcp::setLoopActive(true);
  std::atomic<bool> stop(false);
  std::thread       loop([&stop]() {
    while (!stop) {
      OkMcp::drainLoop();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  bool              threw = false;
  std::string       other;
  try {
    OkMcp::runOnLoop(throwBoom, 2.0);
  } catch (const std::runtime_error &e) {
    threw = std::string(e.what()) == "boom";
  } catch (...) {
    other = "another exception";
  }
  stop = true;
  loop.join();
  OkMcp::resetLoop();
  REQUIRE(other == "");
  REQUIRE(threw);
}

TEST_CASE("The loop thread is known before its first frame", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  OkMcp::setLoopThread();
  runs = 0;
  REQUIRE(OkMcp::runOnLoop(countRun, 0.05));
  REQUIRE(runs == 1);

  SECTION("Waiting for frames on the loop thread fails at once") {
    std::chrono::steady_clock::time_point start =
        std::chrono::steady_clock::now();
    REQUIRE_FALSE(OkMcp::waitFrames(1, 2.0));
    REQUIRE(std::chrono::steady_clock::now() - start <
            std::chrono::milliseconds(500));
  }
  SECTION("Stopping the loop forgets it") {
    OkMcp::setLoopActive(false);
    OkMcp::setLoopActive(true);
    REQUIRE_FALSE(OkMcp::runOnLoop(countRun, 0.02));
    REQUIRE(runs == 1);
  }
  OkMcp::resetLoop();
}

TEST_CASE("Stopping the loop releases queued calls", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  runs                                         = 0;
  bool                                  answer = true;
  std::chrono::steady_clock::time_point start =
      std::chrono::steady_clock::now();
  std::thread caller([&answer]() { answer = OkMcp::runOnLoop(countRun, 5.0); });
  bool        queued = waitQueued(1);
  OkMcp::setLoopActive(false);
  caller.join();
  REQUIRE(queued);
  REQUIRE_FALSE(answer);
  REQUIRE(runs == 0);
  REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  OkMcp::drainLoop();  // a late frame finds nothing to run
  OkMcp::resetLoop();
  REQUIRE(runs == 0);
}

TEST_CASE("Stopping the loop ends a wait for frames", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  bool                                  answer = true;
  std::chrono::steady_clock::time_point start =
      std::chrono::steady_clock::now();
  std::thread waiter([&answer]() { answer = OkMcp::waitFrames(1, 5.0); });
  bool        waiting = waitFrameWaiters(1);
  OkMcp::setLoopActive(false);
  waiter.join();
  OkMcp::resetLoop();
  REQUIRE(waiting);
  REQUIRE_FALSE(answer);
  REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

TEST_CASE("Odd waits answer at once", "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  runs = 0;
  REQUIRE(OkMcp::waitFrames(0, 5.0));
  REQUIRE(OkMcp::waitFrames(-3, 5.0));
  std::chrono::steady_clock::time_point start =
      std::chrono::steady_clock::now();
  REQUIRE_FALSE(OkMcp::runOnLoop(countRun, std::nan("")));
  REQUIRE_FALSE(OkMcp::waitFrames(1, std::nan("")));
  REQUIRE(std::chrono::steady_clock::now() - start <
          std::chrono::milliseconds(500));
  OkMcp::resetLoop();
  REQUIRE(runs == 0);
}

// Deliberately slow (about 5.5 s): it has to outlast the default bounded
// wait to show the unbounded one does not give up. Tagged [slow] so a quick
// run can leave it out with "~[slow]"; the default run keeps it.
TEST_CASE("A negative timeout waits for the loop however long it takes",
          "[mcp-loop][slow]") {
  OkMcp::setLoopActive(true);
  runs = 0;
  std::atomic<bool> answered(false);
  bool              answer = false;
  std::thread       caller([&answer, &answered]() {
    answer   = OkMcp::runOnLoop(countRun, OkMcp::LOOP_WAIT_UNBOUNDED);
    answered = true;
  });
  bool              queued = waitQueued(1);
  // Held past the default wait (5 s): a bounded wait would have given up.
  std::this_thread::sleep_for(
      std::chrono::duration<double>(OkMcp::LOOP_WAIT_SECONDS + 0.5));
  bool early = answered;
  OkMcp::drainLoop();
  // A call that queued after the drain would wait for ever: stopping the
  // loop releases it, so a timing failure fails the test instead of hanging.
  OkMcp::setLoopActive(false);
  caller.join();
  OkMcp::resetLoop();
  REQUIRE(queued);
  REQUIRE_FALSE(early);
  REQUIRE(answer);
  REQUIRE(runs == 1);
}

TEST_CASE("Stopping the loop ends a wait with a negative timeout",
          "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  runs                    = 0;
  bool        callAnswer  = true;
  bool        frameAnswer = true;
  std::thread caller([&callAnswer]() {
    callAnswer = OkMcp::runOnLoop(countRun, OkMcp::LOOP_WAIT_UNBOUNDED);
  });
  std::thread waiter([&frameAnswer]() {
    frameAnswer = OkMcp::waitFrames(1, OkMcp::LOOP_WAIT_UNBOUNDED);
  });
  bool        queued  = waitQueued(1);
  bool        waiting = waitFrameWaiters(1);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  OkMcp::setLoopActive(false);
  caller.join();
  waiter.join();
  OkMcp::resetLoop();
  REQUIRE(queued);
  REQUIRE(waiting);
  REQUIRE_FALSE(callAnswer);
  REQUIRE_FALSE(frameAnswer);
  REQUIRE(runs == 0);
}

TEST_CASE("A wait for frames with a negative timeout ends when they come",
          "[mcp-loop]") {
  OkMcp::setLoopActive(true);
  bool        answer = false;
  std::thread waiter([&answer]() {
    answer = OkMcp::waitFrames(2, OkMcp::LOOP_WAIT_UNBOUNDED);
  });
  bool        waiting = waitFrameWaiters(1);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  OkMcp::drainLoop();
  OkMcp::drainLoop();
  // A waiter that registered after the drains would wait for ever: stopping
  // the loop releases it, so a timing failure fails instead of hanging.
  OkMcp::setLoopActive(false);
  waiter.join();
  OkMcp::resetLoop();
  REQUIRE(waiting);
  REQUIRE(answer);
}

TEST_CASE("Dispatch survives a LOOP tool coming and going", "[mcp-loop]") {
  OkMcp::clear();
  OkMcp::setLoopActive(true);
  std::atomic<bool> stop(false);
  std::atomic<bool> stopLoop(false);
  std::atomic<int>  answers(0);
  std::atomic<int>  unexpected(0);
  std::mutex        firstMutex;
  std::string       firstUnexpected;
  std::thread       loop([&stopLoop]() {
    while (!stopLoop) {
      OkMcp::drainLoop();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  // Threads record what they see; nothing is asserted until all joined.
  std::vector<std::thread> callers;
  for (int t = 0; t < 4; t++) {
    callers.push_back(std::thread(
        [&stop, &answers, &unexpected, &firstMutex, &firstUnexpected]() {
          do {
            std::string answer;
            try {
              answer = OkMcp::dispatch("churn", "{}");
            } catch (...) {
              answer = "dispatch threw";
            }
            answers++;
            if (!expectedChurnAnswer(answer)) {
              unexpected++;
              std::scoped_lock lock(firstMutex);
              if (firstUnexpected.empty()) {
                firstUnexpected = answer;
              }
            }
          } while (!stop);
        }));
  }
  int refused = 0;
  for (int i = 0; i < 200; i++) {
    if (!OkMcp::registerTool("churn", "Comes and goes.", EMPTY, loopTool)) {
      refused++;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    if (!OkMcp::unregisterTool("churn")) {
      refused++;
    }
  }
  stop = true;
  for (size_t t = 0; t < callers.size(); t++) {
    callers[t].join();
  }
  stopLoop = true;
  loop.join();
  OkMcp::resetLoop();
  OkMcp::clear();
  REQUIRE(refused == 0);
  INFO("first unexpected answer: " << firstUnexpected);
  REQUIRE(unexpected == 0);
  REQUIRE(answers >= 4);  // every caller answered at least once
}

TEST_CASE("A stopped loop refuses work from other threads at once",
          "[mcp-loop]") {
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  OkMcp::setLoopActive(false);
  runs = 0;
  std::chrono::steady_clock::time_point start =
      std::chrono::steady_clock::now();
  bool answer = true;
  // From a thread that is not the loop's: nothing would ever drain it, and
  // running it inline would run it on the wrong thread.
  std::thread caller([&answer]() { answer = OkMcp::runOnLoop(countRun, 5.0); });
  caller.join();
  bool frames = OkMcp::waitFrames(1, 5.0);
  bool quick =
      std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500);
  OkMcp::resetLoop();
  REQUIRE_FALSE(answer);
  REQUIRE_FALSE(frames);
  REQUIRE(quick);
  REQUIRE(runs == 0);
}

TEST_CASE("A LOOP tool dispatched to a stopped loop says it stopped",
          "[mcp-loop]") {
  OkMcp::clear();
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  OkMcp::setLoopActive(false);
  runs = 0;
  REQUIRE(OkMcp::registerTool("tick", "Counts.", EMPTY, loopTool));
  // Refused at once, not timed out: the answer must not send the agent
  // looking for a loop that is merely slow.
  std::string out = OkMcp::dispatch("tick", "{}");
  OkMcp::resetLoop();
  OkMcp::clear();
  REQUIRE(out.find("\"isError\":true") != std::string::npos);
  REQUIRE(out.find("tick: the loop has stopped") != std::string::npos);
  REQUIRE(out.find("timed out") == std::string::npos);
  REQUIRE(runs == 0);
}

TEST_CASE("A stopped loop still runs work asked for on the loop thread",
          "[mcp-loop]") {
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  OkMcp::setLoopThread();
  OkMcp::setLoopActive(false);
  runs        = 0;
  bool answer = OkMcp::runOnLoop(countRun, 0.05);
  OkMcp::resetLoop();
  REQUIRE(answer);
  REQUIRE(runs == 1);
}

TEST_CASE("Resetting a stopped loop runs work inline again", "[mcp-loop]") {
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  OkMcp::setLoopActive(false);
  OkMcp::resetLoop();
  runs               = 0;
  bool        answer = true;
  std::thread caller(
      [&answer]() { answer = OkMcp::runOnLoop(countRun, 0.05); });
  caller.join();
  REQUIRE(answer);
  REQUIRE(runs == 1);
  REQUIRE(OkMcp::waitFrames(1, 0.05));  // no loop: nothing to wait for
}
