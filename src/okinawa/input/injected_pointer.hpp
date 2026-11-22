#ifndef OK_INJECTED_POINTER_HPP
#define OK_INJECTED_POINTER_HPP

#include <deque>

/**
 * @brief The pointer an agent drives from outside, delivered frame by
 *        frame the way a hand would deliver it.
 *
 * Window pixels, origin at the top left. Only the state lives here; the
 * application feeds it into its own interface (see OkInput).
 *
 * A PRESS WAITS FOR THE POINTER TO HAVE ARRIVED. A hover-based interface
 * decides what is under the pointer from the frames before the press:
 * Dear ImGui counts an item that allows overlap (a tab, for one) as
 * hovered only once it was hovered the previous frame, so a press that
 * lands on the same frame as the move is lost. So a button going down is
 * held back until the pointer has been seen still where it is for
 * SETTLE_FRAMES frames; what comes after it (a release, the moves of a
 * drag) waits behind it in order, and from a backlog one move or button
 * change is delivered a frame, so every step of a drag is seen. A
 * release is never delivered on the frame of its own press: a click is
 * always seen down for at least one frame.
 *
 * Nothing in it reads a clock or a window: frame() is the frame.
 */
class OkInjectedPointer {
public:
  // Buttons: 0 left, 1 right, 2 middle.
  static const int BUTTONS = 3;
  // How many frames the pointer is seen still before a press there.
  static const int SETTLE_FRAMES = 2;
  // How long the drive goes on after the last call that touched it, in
  // seconds. Long enough that a gesture arriving as several MCP calls is
  // one drive, short enough that a person reaching for their own mouse
  // does not have to wait for it.
  static constexpr double DRIVE_SECONDS = 2.0;

  OkInjectedPointer();

  void moveTo(double x, double y);
  // From where the pointer is going: the last position asked for, even
  // if it has not been delivered yet.
  void moveBy(double dx, double dy);
  void button(int button, bool down);
  void wheel(double notches);

  // One frame has begun: deliver what is due. Called once a frame, before
  // anything reads the state (OkInput::process does).
  void frame();

  // Drop whatever is waiting and let every button go; the position stays.
  void clear();

  /**
   * @brief THE DRIVE: whether the pointer speaks for itself right now.
   *
   * touch() starts or extends it to DRIVE_SECONDS from `now`. It goes
   * quiet on its own after that -- but never while a button is held or
   * something is still waiting to be delivered: an application that
   * stops feeding a pointer whose button is down leaves the button stuck
   * in its interface, and a slow drag would come apart in the middle.
   * end() stops it at once (the physical mouse moved) and lets every
   * button go, so a drive never ends with a button held.
   */
  void touch(double now);
  bool driving(double now) const;
  void end();

  /**
   * @brief Whether the person's own mouse, reported at x,y, ends the
   *        drive.
   *
   * Only a real movement inside the window does: a place other than the
   * last one reported (`seen` false when none was), with the cursor
   * within the window's `width` x `height` (window points, the cursor
   * callback's frame) and over the window as GLFW sees it (`hovered`,
   * GLFW_HOVERED: false when another window lies in front of this one
   * at that place). macOS reports to the focused window the mouse moving
   * anywhere on the screen, so a hand on the mouse over another window
   * or the desktop would otherwise drop every click an agent sends; and
   * a report of the place already known is not a move.
   *
   * With the cursor captured (GLFW_CURSOR_DISABLED, a mouse-look camera)
   * the place reported is virtual and unbounded: a move that takes it
   * past the window's size does not end the drive. An application
   * captures the cursor while the person drives it, so an agent's drive
   * and a capture do not meet in practice.
   */
  static bool physicalMoveEnds(double x, double y, bool seen, double lastX,
                               double lastY, int width, int height,
                               bool hovered);

  double x() const {
    return _x;
  }
  double y() const {
    return _y;
  }
  bool down(int button) const {
    return button >= 0 && button < BUTTONS && _down[button];
  }
  bool anyDown() const;
  // Whether something asked for has not been delivered yet.
  bool pending() const {
    return !_queue.empty();
  }
  // The wheel turned since this was last asked, and clears it.
  double takeWheel();

private:
  enum EventKind {
    EVENT_MOVE,
    EVENT_BUTTON,
    EVENT_WHEEL
  };
  struct Event {
    EventKind kind;
    double    x;
    double    y;
    int       button;
    bool      down;
    double    notches;
  };

  // Put the pointer at x,y, seen first on frame `visible`.
  void place(double x, double y, long visible);

  std::deque<Event> _queue;
  double            _x;
  double            _y;
  // Where the last move asked for leaves the pointer.
  double _tailX;
  double _tailY;
  bool   _down[BUTTONS];
  double _wheel;
  // Frames begun so far, the first frame on which the pointer was seen
  // where it is, and the frame each button's press was first seen on.
  long _frame;
  long _movedFrame;
  long _pressFrame[BUTTONS];
  // When the drive goes quiet, on the caller's clock; zero when it is
  // not running.
  double _until;
};

#endif
