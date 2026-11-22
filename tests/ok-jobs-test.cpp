#include "okinawa/mcp/mcp-internal.hpp"
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/utils/jobs.hpp"
#include "okinawa/utils/logger.hpp"
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
  // Every test starts and ends with no jobs and the registry open, even
  // when a REQUIRE fails halfway: the destructor cancels and joins whatever
  // is still running, so no joinable std::thread outlives the test.
  struct JobsGuard {
    JobsGuard() {
      OkJobs::shutdown();
      OkJobs::reopen();
    }
    ~JobsGuard() {
      OkJobs::shutdown();
      OkJobs::reopen();
    }
  };

  void quick(OkJob &job) {
    job.setProgress(0.5f, "half");
    job.succeed("{\"frames\":8}");
  }
  void slowUntilCancelled(OkJob &job) {
    while (!job.isCancelled()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }
  void throwing(OkJob & /*job*/) {
    throw std::runtime_error("no reference images");
  }
  void silent(OkJob & /*job*/) {}
  // Succeeds, keeps running until cancelled, then says it has returned.
  std::atomic<bool> lingerReturned(false);
  void              succeedThenLinger(OkJob &job) {
    job.succeed("{\"done\":true}");
    while (!job.isCancelled()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    lingerReturned = true;
  }

  bool waitForFlag(const std::atomic<bool> &flag) {
    std::chrono::steady_clock::time_point limit =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!flag && std::chrono::steady_clock::now() < limit) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return flag;
  }

  std::atomic<int> selfWaitResult(-1);
  void             waitsOnItself(OkJob &job) {
    bool ended     = OkJobs::wait(job.getId(), 0.05);
    selfWaitResult = ended ? 1 : 0;
  }

  std::atomic<bool> insideShutdownDone(false);
  void              shutsDownFromInside(OkJob              &/*job*/) {
    OkJobs::shutdown();
    insideShutdownDone = true;
  }
}  // namespace

TEST_CASE("A job runs, reports and ends", "[jobs]") {
  JobsGuard guard;
  int       id    = OkJobs::start("fit", quick);
  bool      ended = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.id == id);
  REQUIRE(info.name == "fit");
  REQUIRE(info.status == "succeeded");
  REQUIRE(info.summaryJson == "{\"frames\":8}");
  REQUIRE(info.text == "half");
  REQUIRE(info.progress == 1.0f);
  REQUIRE(info.seconds >= 0.0);
}

TEST_CASE("A job can be cancelled", "[jobs]") {
  JobsGuard guard;
  int       id         = OkJobs::start("long", slowUntilCancelled);
  bool      endedEarly = OkJobs::wait(id, 0.05);
  REQUIRE_FALSE(endedEarly);
  OkJobInfo running;
  REQUIRE(OkJobs::get(id, running));
  REQUIRE(running.status == "running");
  REQUIRE(OkJobs::cancel(id));
  bool ended = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.status == "cancelled");
}

TEST_CASE("A throwing job fails with its message", "[jobs]") {
  JobsGuard guard;
  int       id    = OkJobs::start("bad", throwing);
  bool      ended = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.status == "failed");
  REQUIRE(info.error == "no reference images");
}

TEST_CASE("A job that says nothing succeeds", "[jobs]") {
  JobsGuard guard;
  int       id    = OkJobs::start("quiet", silent);
  bool      ended = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.status == "succeeded");
  REQUIRE(info.summaryJson == "{}");
}

TEST_CASE("A cancelled job that already succeeded keeps its result", "[jobs]") {
  JobsGuard guard;
  lingerReturned = false;
  int  id        = OkJobs::start("linger", succeedThenLinger);
  bool ended     = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  // The cancel arrives while the work still runs; whatever runJob does
  // once it returns, the job has already ended as succeeded.
  REQUIRE(OkJobs::cancel(id));
  bool returned = waitForFlag(lingerReturned);
  REQUIRE(returned);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.status == "succeeded");
  REQUIRE(info.summaryJson == "{\"done\":true}");
}

TEST_CASE("Waiting on a job from its own work times out", "[jobs]") {
  JobsGuard guard;
  selfWaitResult = -1;
  int  id        = OkJobs::start("self", waitsOnItself);
  bool ended     = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  REQUIRE(selfWaitResult == 0);
}

TEST_CASE("Shutdown can be called twice and from inside a job", "[jobs]") {
  JobsGuard guard;
  int       id = OkJobs::start("long", slowUntilCancelled);
  OkJobs::shutdown();
  OkJobs::shutdown();
  REQUIRE(OkJobs::list().empty());
  OkJobInfo info;
  REQUIRE_FALSE(OkJobs::get(id, info));
  OkJobs::reopen();

  insideShutdownDone = false;
  OkJobs::start("inside", shutsDownFromInside);
  std::chrono::steady_clock::time_point limit =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!insideShutdownDone && std::chrono::steady_clock::now() < limit) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  REQUIRE(insideShutdownDone);
  REQUIRE(OkJobs::list().empty());
}

TEST_CASE("Jobs are listed while kept", "[jobs]") {
  JobsGuard guard;
  int       a = OkJobs::start("a", quick);
  int       b = OkJobs::start("b", silent);
  REQUIRE(a != b);
  bool endedA = OkJobs::wait(a, 2.0);
  bool endedB = OkJobs::wait(b, 2.0);
  REQUIRE(endedA);
  REQUIRE(endedB);
  std::vector<OkJobInfo> all = OkJobs::list();
  REQUIRE(all.size() == 2);
  REQUIRE(all[0].id == a);
  REQUIRE(all[1].id == b);
}

TEST_CASE("Unknown jobs are reported as such", "[jobs]") {
  JobsGuard guard;
  OkJobInfo info;
  REQUIRE_FALSE(OkJobs::get(999999, info));
  REQUIRE_FALSE(OkJobs::cancel(999999));
  REQUIRE(OkJobs::wait(999999, 0.01));  // nothing to wait for
  OkJobs::shutdown();
  REQUIRE(OkJobs::list().empty());
}

TEST_CASE("A shut down registry refuses new jobs until reopened", "[jobs]") {
  JobsGuard guard;
  OkJobs::shutdown();
  OkLogger::clearRecent();
  int refused = OkJobs::start("late", quick);
  REQUIRE(refused == 0);
  REQUIRE(OkJobs::list().empty());
  std::vector<OkLogEntry> errors =
      OkLogger::recent(10, LogLevel::Error, "Jobs");
  REQUIRE(errors.size() == 1);
  REQUIRE(errors[0].message.find("late") != std::string::npos);

  OkJobs::reopen();
  int  id    = OkJobs::start("again", quick);
  bool ended = OkJobs::wait(id, 2.0);
  REQUIRE(id > 0);
  REQUIRE(ended);
}

TEST_CASE("Shutdown names the jobs still running", "[jobs]") {
  JobsGuard guard;
  OkJobs::start("still-going", slowUntilCancelled);
  OkLogger::clearRecent();
  OkJobs::shutdown();
  std::vector<OkLogEntry> warnings =
      OkLogger::recent(10, LogLevel::Warning, "Jobs");
  REQUIRE(warnings.size() == 1);
  REQUIRE(warnings[0].message.find("still-going") != std::string::npos);
}

TEST_CASE("What the work captured is released before the end is seen",
          "[jobs]") {
  JobsGuard            guard;
  std::shared_ptr<int> held(new int(7));
  std::weak_ptr<int>   observed = held;
  OkJobs::Work         work     = [held](OkJob             &/*job*/) {
    // Captures held; does nothing else, so runJob ends the job.
    (void)held;
  };
  held.reset();
  int id       = OkJobs::start("capture", work);
  work         = nullptr;
  bool ended   = OkJobs::wait(id, 2.0);
  bool expired = observed.expired();
  REQUIRE(ended);
  REQUIRE(expired);
}

TEST_CASE("A NaN or negative timeout does not wait", "[jobs]") {
  JobsGuard guard;
  int       id = OkJobs::start("long", slowUntilCancelled);
  std::chrono::steady_clock::time_point before =
      std::chrono::steady_clock::now();
  bool   nanEnded = OkJobs::wait(id, std::numeric_limits<double>::quiet_NaN());
  bool   negEnded = OkJobs::wait(id, -5.0);
  double spent =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - before)
          .count();
  REQUIRE_FALSE(nanEnded);
  REQUIRE_FALSE(negEnded);
  REQUIRE(spent < 1.0);
}

TEST_CASE("What a throwing work captured is released before its failure "
          "is seen",
          "[jobs]") {
  JobsGuard            guard;
  std::shared_ptr<int> held(new int(7));
  std::weak_ptr<int>   observed = held;
  OkJobs::Work         work     = [held](OkJob             &/*job*/) {
    (void)held;
    throw std::runtime_error("broken");
  };
  held.reset();
  int id       = OkJobs::start("capture-throw", work);
  work         = nullptr;
  bool ended   = OkJobs::wait(id, 2.0);
  bool expired = observed.expired();
  REQUIRE(ended);
  REQUIRE(expired);
  OkJobInfo info;
  REQUIRE(OkJobs::get(id, info));
  REQUIRE(info.status == "failed");
  REQUIRE(info.error == "broken");
}

namespace {
  // Where a job's loop work ran, written by that work.
  std::mutex       loopWorkMutex;
  std::thread::id  loopWorkThread;
  std::atomic<int> loopWorkAnswer(-1);

  void asksTheLoop(OkJob & /*job*/) {
    bool ran = OkMcp::runOnLoop(
        [] {
          std::scoped_lock lock(loopWorkMutex);
          loopWorkThread = std::this_thread::get_id();
        },
        2.0);
    loopWorkAnswer = ran ? 1 : 0;
  }
}  // namespace

TEST_CASE("A job's loop work runs on the thread that drains the loop",
          "[jobs]") {
  JobsGuard guard;
  // What OkCore::initialize does on the main thread: the loop is active
  // and this is its thread, whether or not an MCP server ever starts.
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  OkMcp::setLoopThread();
  {
    std::scoped_lock lock(loopWorkMutex);
    loopWorkThread = std::thread::id();
  }
  loopWorkAnswer = -1;
  int id         = OkJobs::start("asks-the-loop", asksTheLoop);
  REQUIRE(id > 0);
  // The frames this thread draws, until the job has its answer.
  std::chrono::steady_clock::time_point limit =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (loopWorkAnswer < 0 && std::chrono::steady_clock::now() < limit) {
    OkMcp::drainLoop();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  bool ended = OkJobs::wait(id, 2.0);
  OkMcp::resetLoop();
  REQUIRE(ended);
  REQUIRE(loopWorkAnswer == 1);
  std::scoped_lock lock(loopWorkMutex);
  REQUIRE(loopWorkThread == std::this_thread::get_id());
}

namespace {
  void parksOnTheLoop(OkJob & /*job*/) {
    OkMcp::runOnLoop([]() {}, OkMcp::LOOP_WAIT_UNBOUNDED);
  }
}  // namespace

// Hidden: what it checks happens after the test, at static teardown. Run it
// alone, under a time limit; the process must exit instead of hanging:
//   xmake run okinawa_test "[.jobs-teardown]"
// A job parked in an unbounded runOnLoop, the loop still active and no
// OkCore::exit: the registry's destructor joins the job's thread, so it has
// to stop the loop first or nothing would ever release the wait.
TEST_CASE("Static teardown releases a job parked in an unbounded loop wait",
          "[.jobs-teardown]") {
  OkJobs::shutdown();
  OkJobs::reopen();
  OkMcp::resetLoop();
  OkMcp::setLoopActive(true);
  int id = OkJobs::start("parked", parksOnTheLoop);
  REQUIRE(id > 0);
  std::chrono::steady_clock::time_point limit =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (okMcpLoopPending() < 1 && std::chrono::steady_clock::now() < limit) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  REQUIRE(okMcpLoopPending() == 1);
  // Left parked on purpose: the registry's destructor must end it.
}
