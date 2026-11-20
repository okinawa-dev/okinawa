#include "okinawa/utils/jobs.hpp"
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace {
  // Every test starts and ends with no jobs, even when a REQUIRE fails
  // halfway: the destructor cancels and joins whatever is still running,
  // so no joinable std::thread outlives the test.
  struct JobsGuard {
    JobsGuard() {
      OkJobs::shutdown();
    }
    ~JobsGuard() {
      OkJobs::shutdown();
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
  // Succeeds, then keeps running until cancelled.
  void succeedThenLinger(OkJob &job) {
    job.succeed("{\"done\":true}");
    while (!job.isCancelled()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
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
  int       id    = OkJobs::start("linger", succeedThenLinger);
  bool      ended = OkJobs::wait(id, 2.0);
  REQUIRE(ended);
  REQUIRE(OkJobs::cancel(id));
  // Give the work time to see the cancel and return through runJob.
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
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
