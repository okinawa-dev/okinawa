#ifndef OK_JOBS_HPP
#define OK_JOBS_HPP

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct OkJobState;

/**
 * @brief The handle a job's work gets: report progress, notice a cancel,
 *        say how it ended.
 *
 * The first of succeed() or fail() ends the job; later calls, and a cancel
 * that arrives after the job ended, change nothing.
 */
class OkJob {
public:
  explicit OkJob(const std::shared_ptr<OkJobState> &state);

  int  getId() const;
  void setProgress(float fraction, const std::string &text);
  bool isCancelled() const;
  void succeed(const std::string &summaryJson);
  void fail(const std::string &message);

private:
  std::shared_ptr<OkJobState> state;
};

struct OkJobInfo {
  int         id;
  std::string name;
  // "running", "succeeded", "failed" or "cancelled".
  std::string status;
  float       progress;
  std::string text;
  std::string summaryJson;
  std::string error;
  double      seconds;  // running time so far, or total once ended
};

/**
 * @brief Long work on worker threads, so nothing waits inside a frame.
 *
 * Work must not touch OpenGL; anything it needs from the loop thread it
 * asks for through OkMcp::runOnLoop. A finished job is kept for
 * KEEP_FINISHED_SECONDS so its result can still be read.
 *
 * Work that returns without calling succeed() or fail() ends as
 * "cancelled" if a cancel was asked for, otherwise "succeeded" with the
 * summary "{}". Work that throws without having called them ends as
 * "failed" with the exception's message. For work that returns or throws
 * without calling succeed() or fail(), whatever it captured is released
 * before the end is seen. Work that does call succeed() or fail() is seen
 * to end at that call, and releases its captures only once it returns.
 */
class OkJobs {
public:
  OkJobs() = delete;

  typedef std::function<void(OkJob &)> Work;

  // The job's id, from 1 up. 0 means refused: the registry was shut down
  // (an error is logged). Ids are reused only after about two billion
  // jobs, and never while a job with that id is still kept.
  static int  start(const std::string &name, const Work &work);
  static bool get(int id, OkJobInfo &out);
  // Every kept job, in id order.
  static std::vector<OkJobInfo> list();
  // Asks the job to stop; true if the job is known. The work notices it
  // through OkJob::isCancelled(). A job that already ended keeps its status.
  static bool cancel(int id);
  // True once the job has ended (or does not exist), false on timeout. A
  // negative or NaN timeout does not wait. Meaningless from inside the
  // job's own work: it can only time out.
  static bool wait(int id, double timeoutSeconds);
  // Cancels every job, waits for every job's work to return, and forgets
  // them; jobs still running are named in a warning. Work must poll
  // isCancelled() or shutdown waits for it to finish on its own. From then
  // on start() refuses new jobs until reopen(). Called by OkCore::exit, and
  // at static teardown for an application that never reached it; safe to
  // call more than once. It should not be called from a job's work: that
  // job's own thread cannot be joined, so it is detached and left to
  // finish on its own.
  static void shutdown();
  // Accepts new jobs again after shutdown(). Called by OkCore::initialize,
  // so an engine initialised again after exit runs jobs; also for tests.
  static void reopen();

  static const double KEEP_FINISHED_SECONDS;
};

#endif  // OK_JOBS_HPP
