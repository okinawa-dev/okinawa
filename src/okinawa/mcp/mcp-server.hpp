#ifndef OK_MCP_SERVER_HPP
#define OK_MCP_SERVER_HPP

#include <string>

/**
 * @brief In-engine MCP (Model Context Protocol) server.
 *
 * Lets an external agent connect to a running okinawa app over local HTTP
 * and drive it through MCP tools such as view_frame, which returns the
 * rendered frame as an image. The public surface deliberately exposes no HTTP
 * or JSON types: all of that lives behind the Impl pimpl in the .cpp, so
 * consumers do not inherit those dependencies.
 *
 * Compiled only when OKINAWA_WITH_MCP is defined (xmake option "mcp").
 * The tools themselves live in the OkMcp registry (mcp-tools.hpp): start()
 * registers the built-ins there, and tools/list and tools/call go through
 * it, so an application's own tools are served the same way.
 *
 * Threading: the HTTP server runs on its own thread; tool calls that touch
 * OpenGL are marshalled onto the engine loop thread through the registry's
 * loop queue (OkMcp::runOnLoop). The queue is the engine's: OkCore
 * activates it in initialize, drains it every frame and stops it in exit;
 * the server never turns it on or off.
 */
class OkMcpServer {
public:
  explicit OkMcpServer(int port);
  ~OkMcpServer();

  // Non-copyable (owns a server thread and its listening socket).
  OkMcpServer(const OkMcpServer &)            = delete;
  OkMcpServer &operator=(const OkMcpServer &) = delete;

  // Binds 127.0.0.1:port on the calling thread, registers the built-in
  // and engine tools, and starts serving on a thread of its own. False
  // when the port cannot be bound; nothing is served then.
  bool start();
  // Why the last start() failed, as the on-screen notice says it: "port N
  // is in use" when something else listens on it, "could not listen on
  // port N" for any other reason (or "could not listen on port N (in
  // use?)" where the platform cannot tell). "" after a start that worked.
  const std::string &startError() const;
  // Stop serving and join the server thread. From then on the built-ins
  // refuse to run, so nothing they do reaches the engine after this
  // returns. A request waiting for a frame is not cancelled here: stop the
  // loop first (OkCore::exit does) and it answers at once; otherwise it
  // waits out its own timeout before the join can finish. Does nothing if
  // start never succeeded.
  void stop();

  // Notes that a frame was drawn, for the measured frame rate get_state
  // reports. Called from the engine loop thread once per frame.
  void frameDrawn();

private:
  struct Impl;
  Impl *_impl;
};

#endif  // OK_MCP_SERVER_HPP
