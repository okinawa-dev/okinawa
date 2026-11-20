#ifndef OK_MCP_NOTICE_HPP
#define OK_MCP_NOTICE_HPP

#include <string>

/**
 * @brief A line on screen while the MCP server is not running although
 *        the application asked for it.
 *
 * An agent cannot see a log, and a person cannot see why the agent cannot
 * connect, so it is said where both look: on the frame, which the person
 * sees and any capture shows. Modelled on OkInputNotice. It sits in the
 * top right corner: the input notice is at the bottom left and the stats
 * panel at the top left, so none of them covers another.
 */
class OkMcpNotice {
public:
  OkMcpNotice() = delete;

  // Put text on screen from the next frame on, or take it away.
  static void show(const std::string &text);
  static void hide();

  // Show, hide and word the notice for this frame. Called once per frame
  // by the engine loop; does nothing at all while there is nothing to say.
  static void update();

  // Drop the UI. Called by OkCore::exit.
  static void shutdown();
};

#endif  // OK_MCP_NOTICE_HPP
