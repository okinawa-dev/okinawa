// src/okinawa/mcp/mcp-tools.hpp
#ifndef OK_MCP_TOOLS_HPP
#define OK_MCP_TOOLS_HPP

#include <functional>
#include <string>
#include <vector>

/**
 * @brief The arguments of one tool call, read by type.
 *
 * Holds the parsed JSON behind a pimpl, so an application's header never
 * sees a JSON type. Every getter takes a fallback, returned when the key
 * is missing or holds another type; the registry has already checked the
 * call against the tool's schema, so a fallback is a default, not a
 * silent repair.
 */
class OkMcpArgs {
public:
  explicit OkMcpArgs(const std::string &jsonText);
  OkMcpArgs(const OkMcpArgs &other);
  OkMcpArgs &operator=(const OkMcpArgs &other);
  ~OkMcpArgs();

  bool        has(const std::string &key) const;
  std::string getString(const std::string &key,
                        const std::string &fallback) const;
  double      getNumber(const std::string &key, double fallback) const;
  int         getInt(const std::string &key, int fallback) const;
  bool        getBool(const std::string &key, bool fallback) const;
  std::vector<std::string> getStringList(const std::string &key) const;
  // A nested value as JSON text, or "" when missing.
  std::string getJson(const std::string &key) const;
  // The whole call as JSON text.
  std::string text() const;

private:
  friend struct OkMcpAccess;  // engine-internal JSON access
  struct Impl;
  Impl *_impl;
};

/**
 * @brief What a tool answers: text, JSON text and images, or an error.
 */
class OkMcpResult {
public:
  OkMcpResult();

  void addText(const std::string &text);
  // JSON travels as text content: JSON text is re-dumped compactly; anything
  // else is kept as plain text.
  void addJson(const std::string &jsonText);
  void addPng(const std::vector<unsigned char> &png);
  void addImageRgba(const std::vector<unsigned char> &rgba, int width,
                    int height);
  void setError(const std::string &message);
  bool isError() const {
    return error;
  }
  // The MCP result object: {"content": [...], "isError": bool}.
  std::string toJsonText() const;

private:
  friend struct OkMcpAccess;  // engine-internal JSON access
  struct Part {
    bool        image;
    std::string data;  // text, or base64 PNG
  };
  std::vector<Part> parts;
  bool              error;
};

/**
 * @brief Where a tool's handler runs.
 *
 * LOOP: between frames, on the thread that holds the OpenGL context.
 * REQUEST: on the HTTP thread, for tools that wait (jobs, frames); such a
 * handler must reach engine state only through OkMcp::runOnLoop.
 */
enum class OkMcpThread {
  LOOP,
  REQUEST
};

typedef std::function<OkMcpResult(const OkMcpArgs &)> OkMcpHandler;
typedef std::function<std::string()>                  OkMcpStateProvider;

/**
 * @brief The registry of MCP tools and state sections.
 *
 * Always compiled, also without the server, so an application builds the
 * same either way. The server lists and calls what is registered here.
 */
class OkMcp {
public:
  OkMcp() = delete;

  // False when: the name is empty or taken; the handler is empty; the
  // schema does not parse; the schema is not an object with an object
  // "properties" whose values are objects; or "required" is present and is
  // not an array of strings that are all declared in "properties".
  //
  // Calls are checked against the schema before the handler runs. Checked:
  // unknown arguments (refused unless additionalProperties is exactly true),
  // required, type (string, number, integer, boolean, array, object), enum
  // and array items. Not checked: nested object properties and the "null"
  // type.
  static bool registerTool(const std::string  &name,
                           const std::string  &description,
                           const std::string  &inputSchemaJson,
                           const OkMcpHandler &handler,
                           OkMcpThread         thread = OkMcpThread::LOOP);
  // A LOOP call queued before the tool was unregistered (or unregistered
  // and registered again) does not run its handler; it answers an error.
  // The check is made when the call starts on the loop thread, so an
  // unregister that races that start may come too late to stop it. A
  // REQUEST handler, or a LOOP handler already running, may still be
  // running when this returns.
  static bool                     unregisterTool(const std::string &name);
  static bool                     hasTool(const std::string &name);
  static std::vector<std::string> toolNames();
  // [{"name","description","inputSchema"}...] for tools/list.
  static std::string toolsListJson();

  // Adds a section to get_state. False for an empty name or provider, or a
  // name get_state already uses or another section holds.
  static bool registerState(const std::string        &name,
                            const OkMcpStateProvider &provider);
  static bool unregisterState(const std::string &name);
  // {"<name>": <section>...}; call on the loop thread.
  static std::string stateJson();

  // "" when the arguments fit the schema, otherwise the reason.
  static std::string validate(const std::string &inputSchemaJson,
                              const std::string &argumentsJson);

  // Validates and runs a tool on the calling thread, whatever its
  // OkMcpThread. Returns the MCP result object as JSON text. For tests
  // and for code already on the loop thread.
  static std::string call(const std::string &name,
                          const std::string &argumentsJson);
  // What the HTTP server uses: LOOP tools go through the loop queue.
  static std::string dispatch(const std::string &name,
                              const std::string &argumentsJson);

  // Runs work on the loop thread and waits for it.
  //
  // The loop is in one of three states. Never activated (before
  // OkCore::initialize, which activates it, or a test): the work runs
  // inline on the calling thread. Active: it runs
  // inline when already on the loop thread, otherwise it is queued for the
  // next drainLoop. Stopped (turned off): it runs
  // inline on the loop thread, and from any other thread it is refused at
  // once, because nothing will drain it and running it there would run it
  // on the wrong thread while the engine may be going away.
  //
  // A call not started within timeoutSeconds (at most an hour; NaN: no
  // wait at all; negative: no limit, until it starts or the loop stops or
  // is reset) is cancelled and never runs; the answer is then false,
  // as it is when the loop stops first or has stopped. A call that started
  // is waited for to the end, and what it throws is rethrown here, as it
  // would be inline.
  //
  // Never wait with no limit from a thread the loop thread blocks on
  // (OkJobs::wait or a join on the loop thread, an exit callback there
  // waiting for the job): the loop draws no frame while blocked, so the
  // two wait for each other for ever. Same for waitFrames.
  static bool runOnLoop(const std::function<void()> &work,
                        double timeoutSeconds = LOOP_WAIT_SECONDS);
  // The engine loop calls this once a frame, before the swap, in every
  // build and whether or not an MCP server is running.
  static void drainLoop();
  // Turning the loop on makes it active; a loop that had stopped forgets
  // its thread then, while one never activated keeps a thread named by
  // setLoopThread. Turning it off stops it, whether or not it was ever
  // active: every call still waiting to start is cancelled (their
  // runOnLoop answers false), so no caller waits at shutdown, and later
  // calls from any thread but the loop's are refused.
  static void setLoopActive(bool active);
  // Back to never activated, with no loop thread, releasing anything still
  // queued or waiting for frames: for tests, and an engine that exits and
  // initialises again.
  static void resetLoop();
  // Names the calling thread as the loop thread, so runOnLoop from it runs
  // inline even before its first drainLoop. Call from the thread that will
  // drain, before the first frame (OkCore::initialize does).
  // Each drainLoop while the loop is active names its thread again.
  static void          setLoopThread();
  static unsigned long frameCount();
  // True when `frames` frames have been drained after the call, at once
  // when frames <= 0 or the loop was never activated. False at once on the
  // loop thread, which would wait for frames only it can draw, and when the
  // loop has stopped; false when it is turned off during the wait.
  // timeoutSeconds is read as runOnLoop's: negative waits with no limit.
  static bool waitFrames(int frames, double timeoutSeconds);

  // The tools that need no HTTP: view_target, get_log, jobs, wait_frames.
  // Called by the server on start; tests call it directly. Idempotent.
  static void registerEngineTools();

  // Drops every tool and section (tests).
  static void clear();

  static const double LOOP_WAIT_SECONDS;
  // A timeout for runOnLoop and waitFrames with no limit: the wait ends
  // when the work starts (or the frames come) or the loop stops or is
  // reset. Never from a thread the loop thread blocks on (see runOnLoop).
  static const double LOOP_WAIT_UNBOUNDED;
};

#endif  // OK_MCP_TOOLS_HPP
