#include "jobs.hpp"

#include "../mcp/mcp-internal.hpp"
#include "logger.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <thread>

struct OkJobState {
  int                     id;
  std::string             name;
  std::mutex              mutex;
  std::condition_variable ended;
  std::atomic<bool>       cancel;
  bool                    finished;
  // Set by runJob as its very last step: the thread is about to return,
  // so joining it cannot block for longer than that.
  bool                                  returned;
  std::string                           status;
  float                                 progress;
  std::string                           text;
  std::string                           summary;
  std::string                           error;
  std::chrono::steady_clock::time_point startedAt;
  std::chrono::steady_clock::time_point endedAt;
};

namespace {
  struct JobEntry {
    std::shared_ptr<OkJobState>  state;
    std::shared_ptr<std::thread> thread;
  };

  struct JobRegistry;
  void shutdownRegistry(JobRegistry &r, bool logRunning);

  // Function-local (see registry()) so it exists before any static
  // initialiser elsewhere could start a job.
  struct JobRegistry {
    std::mutex              mutex;
    std::map<int, JobEntry> jobs;
    int                     nextId;
    bool                    closed;
    // Set once static teardown has begun: the logger may be gone.
    bool tearingDown;

    JobRegistry() {
      nextId      = 1;
      closed      = false;
      tearingDown = false;
      // The loop's queue and frame clock are function-local statics too.
      // Reaching them now builds them before this registry, so they are
      // torn down after it and the destructor below can still stop the
      // loop.
      okMcpLoopPending();
      okMcpFrameWaiters();
    }

    // An application that leaves main without OkCore::exit would destroy
    // still-joinable threads here, and that is std::terminate. Same reason
    // as OkAsyncLoader's WorkerReaper. Nothing is logged: the logger may
    // already be gone. A destructor that throws during static teardown is
    // the same abort, so whatever shutdown runs into stops here.
    // The loop is stopped before the joins, as OkCore::exit does: a job
    // parked in an unbounded runOnLoop or waitFrames is released instead
    // of hanging the exit, since no frame will ever drain it now.
    ~JobRegistry() {
      {
        std::scoped_lock lock(mutex);
        tearingDown = true;
      }
      try {
        OkMcp::setLoopActive(false);
        shutdownRegistry(*this, false);
      } catch (...) {  // NOLINT(bugprone-empty-catch)
      }
    }
  };

  JobRegistry &registry() {
    static JobRegistry instance;
    return instance;
  }

  // Ends the job unless it already ended. Caller holds s.mutex.
  void finishLocked(OkJobState &s, const std::string &status) {
    if (s.finished) {
      return;
    }
    s.finished = true;
    s.status   = status;
    s.endedAt  = std::chrono::steady_clock::now();
    s.ended.notify_all();
  }

  void runJob(const std::shared_ptr<OkJobState> &state,
              std::shared_ptr<OkJobs::Work>      work) {
    OkJob       job(state);
    bool        threw = false;
    std::string failure;
    try {
      (*work)(job);
    } catch (const std::exception &e) {
      threw   = true;
      failure = e.what();
    } catch (...) {
      threw   = true;
      failure = "unknown exception";
    }
    // The only owner of the work: start() moved it into this thread, and
    // std::thread moves its arguments into the call. Whatever the work
    // captured is released here, before a failure or the end is signalled
    // below, so a waiter never wakes while the captures are still alive.
    work.reset();
    if (threw) {
      job.fail(failure);
    }
    // The default summary and status are decided under one lock, so a waiter
    // woken by the end reads a complete result.
    std::scoped_lock lock(state->mutex);
    if (!state->finished) {
      bool cancelled = state->cancel;
      if (!cancelled && state->summary.empty()) {
        state->summary = "{}";
      }
      finishLocked(*state, cancelled ? "cancelled" : "succeeded");
    }
    // Last step: nothing runs after this but releasing the lock and the
    // state, so prune may join this thread.
    state->returned = true;
  }

  OkJobInfo infoOf(OkJobState &s) {
    std::scoped_lock lock(s.mutex);
    OkJobInfo        info;
    info.id          = s.id;
    info.name        = s.name;
    info.status      = s.status;
    info.progress    = s.progress;
    info.text        = s.text;
    info.summaryJson = s.summary;
    info.error       = s.error;
    std::chrono::steady_clock::time_point end =
        s.finished ? s.endedAt : std::chrono::steady_clock::now();
    info.seconds = std::chrono::duration<double>(end - s.startedAt).count();
    return info;
  }

  // Moves the jobs that ended long enough ago and whose work has returned
  // out of the registry into `stale`. A job that ended but whose work goes
  // on after succeed() stays until a later prune or shutdown. Caller holds
  // the registry mutex and joins `stale` after releasing it.
  void prune(std::vector<JobEntry> &stale) {
    std::map<int, JobEntry>              &jobs = registry().jobs;
    std::chrono::steady_clock::time_point now =
        std::chrono::steady_clock::now();
    std::map<int, JobEntry>::iterator it = jobs.begin();
    while (it != jobs.end()) {
      OkJobState &s       = *it->second.state;
      bool        expired = false;
      {
        std::scoped_lock lock(s.mutex);
        expired = s.finished && s.returned &&
                  std::chrono::duration<double>(now - s.endedAt).count() >
                      OkJobs::KEEP_FINISHED_SECONDS;
      }
      if (expired) {
        stale.push_back(it->second);
        it = jobs.erase(it);
      } else {
        it++;
      }
    }
  }

  // A job's own thread cannot join itself: it is detached and finishes on
  // its own (it only holds its own state).
  void joinAll(std::vector<JobEntry> &entries) {
    std::thread::id self = std::this_thread::get_id();
    for (size_t i = 0; i < entries.size(); i++) {
      if (!entries[i].thread || !entries[i].thread->joinable()) {
        continue;
      }
      std::thread &t = *entries[i].thread;
      if (t.get_id() == self) {
        t.detach();
      } else {
        t.join();
      }
    }
  }

  // Next id not in use, from 1 up, wrapping before int overflows. Caller
  // holds the registry mutex.
  int nextFreeId(JobRegistry &r) {
    for (;;) {
      int id = r.nextId;
      if (r.nextId == std::numeric_limits<int>::max()) {
        r.nextId = 1;
      } else {
        r.nextId++;
      }
      if (r.jobs.find(id) == r.jobs.end()) {
        return id;
      }
    }
  }

  void shutdownRegistry(JobRegistry &r, bool logRunning) {
    std::vector<JobEntry> all;
    {
      std::scoped_lock lock(r.mutex);
      r.closed = true;
      for (std::map<int, JobEntry>::iterator it = r.jobs.begin();
           it != r.jobs.end(); it++) {
        all.push_back(it->second);
      }
      r.jobs.clear();
    }
    std::string running;
    for (size_t i = 0; i < all.size(); i++) {
      OkJobState &s = *all[i].state;
      s.cancel      = true;
      if (logRunning) {
        std::scoped_lock lock(s.mutex);
        if (!s.finished) {
          if (!running.empty()) {
            running += ", ";
          }
          running += s.name + " (" + std::to_string(s.id) + ")";
        }
      }
    }
    if (!running.empty()) {
      OkLogger::warning("Jobs", "Shutting down, waiting for jobs still "
                                "running: " +
                                    running);
    }
    joinAll(all);
  }

  std::shared_ptr<OkJobState> find(int id) {
    JobRegistry                      &r = registry();
    std::scoped_lock                  lock(r.mutex);
    std::map<int, JobEntry>::iterator it = r.jobs.find(id);
    if (it == r.jobs.end()) {
      return std::shared_ptr<OkJobState>();
    }
    return it->second.state;
  }
}  // namespace

const double OkJobs::KEEP_FINISHED_SECONDS = 600.0;

OkJob::OkJob(const std::shared_ptr<OkJobState> &s) {
  state = s;
}

int OkJob::getId() const {
  return state->id;
}

void OkJob::setProgress(float fraction, const std::string &text) {
  std::scoped_lock lock(state->mutex);
  if (state->finished) {
    return;
  }
  state->progress = fraction;
  state->text     = text;
}

bool OkJob::isCancelled() const {
  return state->cancel;
}

void OkJob::succeed(const std::string &summaryJson) {
  std::scoped_lock lock(state->mutex);
  if (state->finished) {
    return;
  }
  state->summary  = summaryJson;
  state->progress = 1.0f;
  finishLocked(*state, "succeeded");
}

void OkJob::fail(const std::string &message) {
  std::scoped_lock lock(state->mutex);
  if (state->finished) {
    return;
  }
  state->error = message;
  finishLocked(*state, "failed");
}

int OkJobs::start(const std::string &name, const Work &work) {
  std::shared_ptr<OkJobState> state = std::make_shared<OkJobState>();
  state->name                       = name;
  state->cancel                     = false;
  state->finished                   = false;
  state->returned                   = false;
  state->status                     = "running";
  state->progress                   = 0.0f;
  state->startedAt                  = std::chrono::steady_clock::now();
  std::shared_ptr<Work> shared      = std::make_shared<Work>(work);
  std::vector<JobEntry> stale;
  int                   id = 0;
  {
    JobRegistry     &r = registry();
    std::scoped_lock lock(r.mutex);
    if (r.closed) {
      if (r.tearingDown) {
        return 0;
      }
      OkLogger::error("Jobs",
                      "Refused to start '" + name + "': jobs were shut down");
      return 0;
    }
    id        = nextFreeId(r);
    state->id = id;
    // The entry goes in before the thread exists, so nothing that can throw
    // runs while a joinable thread is held: if the thread cannot be made,
    // the entry is taken out again and nothing is left behind.
    JobEntry &entry = r.jobs[id];
    entry.state     = state;
    try {
      // runJob never takes the registry lock, so starting it under that
      // lock is safe. The work is moved in: the thread is its only owner.
      entry.thread =
          std::make_shared<std::thread>(runJob, state, std::move(shared));
    } catch (...) {
      r.jobs.erase(id);
      throw;
    }
    prune(stale);
  }
  joinAll(stale);
  return id;
}

bool OkJobs::get(int id, OkJobInfo &out) {
  std::shared_ptr<OkJobState> state = find(id);
  if (!state) {
    return false;
  }
  out = infoOf(*state);
  return true;
}

std::vector<OkJobInfo> OkJobs::list() {
  std::vector<std::shared_ptr<OkJobState>> states;
  std::vector<JobEntry>                    stale;
  {
    JobRegistry     &r = registry();
    std::scoped_lock lock(r.mutex);
    prune(stale);
    for (std::map<int, JobEntry>::iterator it = r.jobs.begin();
         it != r.jobs.end(); it++) {
      states.push_back(it->second.state);
    }
  }
  joinAll(stale);
  std::vector<OkJobInfo> out;
  out.reserve(states.size());
  for (size_t i = 0; i < states.size(); i++) {
    out.push_back(infoOf(*states[i]));
  }
  return out;
}

bool OkJobs::cancel(int id) {
  std::shared_ptr<OkJobState> state = find(id);
  if (!state) {
    return false;
  }
  state->cancel = true;
  return true;
}

bool OkJobs::wait(int id, double timeoutSeconds) {
  std::shared_ptr<OkJobState> state = find(id);
  if (!state) {
    return true;
  }
  // NaN and negatives do not wait; the clamp keeps the deadline from
  // overflowing the clock.
  double seconds = 0.0;
  if (timeoutSeconds > 0.0) {
    seconds = std::min(timeoutSeconds, 86400.0);
  }
  std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() +
      std::chrono::duration_cast<std::chrono::steady_clock::duration>(
          std::chrono::duration<double>(seconds));
  std::unique_lock<std::mutex> lock(state->mutex);
  while (!state->finished) {
    if (state->ended.wait_until(lock, deadline) == std::cv_status::timeout) {
      return state->finished;
    }
  }
  return true;
}

void OkJobs::shutdown() {
  shutdownRegistry(registry(), true);
}

void OkJobs::reopen() {
  JobRegistry     &r = registry();
  std::scoped_lock lock(r.mutex);
  r.closed = false;
}
