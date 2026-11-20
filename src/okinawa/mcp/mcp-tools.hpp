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
  // A REQUEST handler, or a LOOP handler already running, may still be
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

  // Runs work on the loop thread and waits for it. Runs it inline when no
  // loop is draining the queue or when already on the loop thread. A call
  // not started within timeoutSeconds is cancelled and never runs; the
  // answer is then false. A call that started is waited for to the end.
  static bool runOnLoop(const std::function<void()> &work,
                        double timeoutSeconds = LOOP_WAIT_SECONDS);
  // The engine loop calls this once a frame, before the swap.
  static void drainLoop();
  // Also forgets which thread drained last; the next drainLoop names it.
  static void          setLoopActive(bool active);
  static unsigned long frameCount();
  // True when `frames` frames have been drained after the call.
  static bool waitFrames(int frames, double timeoutSeconds);

  // The tools that need no HTTP: view_target, get_log, jobs, wait_frames.
  // Called by the server on start; tests call it directly. Idempotent.
  static void registerEngineTools();

  // Drops every tool and section (tests).
  static void clear();

  static const double LOOP_WAIT_SECONDS;
};

#endif  // OK_MCP_TOOLS_HPP
