#include "jobs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
#include <thread>

struct OkJobState {
  int                                   id;
  std::string                           name;
  std::mutex                            mutex;
  std::condition_variable               ended;
  std::atomic<bool>                     cancel;
  bool                                  finished;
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

  // Function-local so it exists before any static initialiser elsewhere
  // could start a job.
  struct JobRegistry {
    std::mutex              mutex;
    std::map<int, JobEntry> jobs;
    int                     nextId;

    JobRegistry() {
      nextId = 1;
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

  void runJob(std::shared_ptr<OkJobState> state, OkJobs::Work work) {
    OkJob job(state);
    try {
      work(job);
    } catch (const std::exception &e) {
      job.fail(e.what());
    } catch (...) {
      job.fail("unknown exception");
    }
    // Whatever the work captured is released before the job is seen to end.
    work = nullptr;
    // The default summary and status are decided under one lock, so a waiter
    // woken by the end reads a complete result.
    std::scoped_lock lock(state->mutex);
    if (state->finished) {
      return;
    }
    bool cancelled = state->cancel;
    if (!cancelled && state->summary.empty()) {
      state->summary = "{}";
    }
    finishLocked(*state, cancelled ? "cancelled" : "succeeded");
    // Nothing runs after this but releasing the lock and the state.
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

  // Moves the jobs that ended long enough ago out of the registry into
  // `stale`. Caller holds the registry mutex and joins `stale` after
  // releasing it: work may go on after succeed() and may itself call into
  // OkJobs, so a thread is never joined under the registry lock.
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
        expired = s.finished &&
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
      std::thread &t = *entries[i].thread;
      if (!t.joinable()) {
        continue;
      }
      if (t.get_id() == self) {
        t.detach();
      } else {
        t.join();
      }
    }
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
  std::shared_ptr<OkJobState> state(new OkJobState());
  state->name      = name;
  state->cancel    = false;
  state->finished  = false;
  state->status    = "running";
  state->progress  = 0.0f;
  state->startedAt = std::chrono::steady_clock::now();
  std::vector<JobEntry> stale;
  int                   id = 0;
  {
    JobRegistry     &r = registry();
    std::scoped_lock lock(r.mutex);
    prune(stale);
    id        = r.nextId;
    state->id = id;
    r.nextId++;
    JobEntry entry;
    entry.state = state;
    // The thread starts after the id is set; runJob never takes the
    // registry lock, so starting it under that lock is safe.
    entry.thread =
        std::shared_ptr<std::thread>(new std::thread(runJob, state, work));
    r.jobs[id] = entry;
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
  // Clamped so the deadline never overflows the clock.
  double seconds = std::min(std::max(timeoutSeconds, 0.0), 86400.0);
  std::chrono::milliseconds timeout(static_cast<long long>(seconds * 1000.0));
  std::unique_lock<std::mutex> lock(state->mutex);
  return state->ended.wait_for(lock, timeout,
                               [&state]() { return state->finished; });
}

void OkJobs::shutdown() {
  std::vector<JobEntry> all;
  {
    JobRegistry     &r = registry();
    std::scoped_lock lock(r.mutex);
    for (std::map<int, JobEntry>::iterator it = r.jobs.begin();
         it != r.jobs.end(); it++) {
      all.push_back(it->second);
    }
    r.jobs.clear();
  }
  for (size_t i = 0; i < all.size(); i++) {
    all[i].state->cancel = true;
  }
  joinAll(all);
}
