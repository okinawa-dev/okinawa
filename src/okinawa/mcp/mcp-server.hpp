#ifndef OK_MCP_SERVER_HPP
#define OK_MCP_SERVER_HPP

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
 * loop queue, drained by drainCommands(), which must be called once per
 * frame from OkCore::loop.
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
  // Stop serving and join the server thread. Calls still waiting for the
  // loop are cancelled and the built-ins refuse to run, so nothing reaches
  // the engine after this returns. Does nothing if start never succeeded.
  void stop();

  // Run any queued tool calls on the calling thread. MUST be called from
  // the engine loop thread (the one holding the OpenGL context), once per
  // frame, after the scene is rendered and before the buffers are swapped.
  void drainCommands();

private:
  struct Impl;
  Impl *_impl;
};

#endif  // OK_MCP_SERVER_HPP
