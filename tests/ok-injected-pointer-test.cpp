#include "okinawa/input/injected_pointer.hpp"
#include <catch2/catch_test_macros.hpp>

// The injected pointer, frame by frame, with no window.
//
// A hover-based interface decides what is under the pointer from where
// it was on the frames before, so a press that arrives on the same frame
// as the pointer is a press on whatever it used to be over -- or on
// nothing: Dear ImGui counts an item that allows overlap (a tab) as
// hovered only once it was hovered the frame before, and a click moved
// and pressed at once never reaches it. A hand always gets there first;
// the injected pointer has to as well.

namespace {

  // One frame of what an application reads: where, and button 0.
  struct Seen {
    double x;
    double y;
    bool   down;
  };

  Seen frame(OkInjectedPointer &pointer) {
    pointer.frame();
    Seen s;
    s.x    = pointer.x();
    s.y    = pointer.y();
    s.down = pointer.down(0);
    return s;
  }

}  // namespace

TEST_CASE("A press waits until the pointer has been seen where it is",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(40.0, 30.0);
  pointer.button(0, true);
  // Seen still, unpressed, for the settle frames...
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES; i++) {
    Seen s = frame(pointer);
    REQUIRE(s.x == 40.0);
    REQUIRE(s.y == 30.0);
    REQUIRE_FALSE(s.down);
    REQUIRE(pointer.pending());
  }
  // ...and pressed there on the next.
  Seen s = frame(pointer);
  REQUIRE(s.down);
  REQUIRE(s.x == 40.0);
  REQUIRE_FALSE(pointer.pending());
}

TEST_CASE("A pointer already still is pressed on the next frame",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(5.0, 5.0);
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES + 1; i++) {
    frame(pointer);
  }
  pointer.button(0, true);
  REQUIRE(frame(pointer).down);
}

TEST_CASE("A move to where the pointer already is does not hold a press back",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(5.0, 5.0);
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES + 1; i++) {
    frame(pointer);
  }
  pointer.moveTo(5.0, 5.0);
  pointer.button(0, true);
  REQUIRE(frame(pointer).down);
}

TEST_CASE("A release sent before its press was seen comes after it",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(1.0, 2.0);
  pointer.button(0, true);
  pointer.button(0, false);
  int framesDown = 0;
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES + 3; i++) {
    if (frame(pointer).down) {
      framesDown++;
    }
  }
  // Down for exactly one frame: a click, not nothing.
  REQUIRE(framesDown == 1);
  REQUIRE_FALSE(pointer.pending());
}

TEST_CASE("A release waits out its press's frame, and is immediate after",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.button(0, true);
  REQUIRE(frame(pointer).down);
  // Still the frame the press is seen on: the release is the next one's.
  pointer.button(0, false);
  REQUIRE(pointer.down(0));
  REQUIRE_FALSE(frame(pointer).down);

  pointer.button(0, true);
  REQUIRE(frame(pointer).down);
  frame(pointer);
  pointer.button(0, false);
  REQUIRE_FALSE(pointer.down(0));
}

TEST_CASE("A drag starts where it was pressed and is seen step by step",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(2.0, 0.0);
  pointer.button(0, true);
  pointer.moveTo(10.0, 0.0);
  pointer.moveTo(20.0, 0.0);
  pointer.button(0, false);

  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES; i++) {
    Seen s = frame(pointer);
    REQUIRE(s.x == 2.0);
    REQUIRE_FALSE(s.down);
  }
  Seen pressed = frame(pointer);
  REQUIRE(pressed.x == 2.0);
  REQUIRE(pressed.down);
  Seen first = frame(pointer);
  REQUIRE(first.x == 10.0);
  REQUIRE(first.down);
  Seen second = frame(pointer);
  REQUIRE(second.x == 20.0);
  REQUIRE(second.down);
  Seen released = frame(pointer);
  REQUIRE(released.x == 20.0);
  REQUIRE_FALSE(released.down);
  REQUIRE_FALSE(pointer.pending());
}

TEST_CASE("A relative move counts from where the pointer is going",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.moveTo(10.0, 10.0);
  pointer.button(0, true);
  pointer.moveBy(5.0, -5.0);
  // Not applied yet, but measured from the queued 10,10.
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES + 2; i++) {
    frame(pointer);
  }
  REQUIRE(pointer.x() == 15.0);
  REQUIRE(pointer.y() == 5.0);
}

TEST_CASE("The wheel turns at once when nothing is waiting, in order "
          "otherwise",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.wheel(2.0);
  REQUIRE(pointer.takeWheel() == 2.0);
  REQUIRE(pointer.takeWheel() == 0.0);

  pointer.moveTo(3.0, 3.0);
  pointer.button(0, true);
  pointer.wheel(1.0);
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES; i++) {
    frame(pointer);
    REQUIRE(pointer.takeWheel() == 0.0);
  }
  frame(pointer);  // the press
  frame(pointer);  // then the wheel
  REQUIRE(pointer.takeWheel() == 1.0);
}

TEST_CASE("Clearing drops what is waiting and lets every button go",
          "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.button(1, true);
  frame(pointer);
  REQUIRE(pointer.down(1));
  pointer.moveTo(9.0, 9.0);
  pointer.button(0, true);
  pointer.clear();
  REQUIRE_FALSE(pointer.pending());
  REQUIRE_FALSE(pointer.down(1));
  for (int i = 0; i < OkInjectedPointer::SETTLE_FRAMES + 2; i++) {
    REQUIRE_FALSE(frame(pointer).down);
  }
}

TEST_CASE("A button out of range is ignored", "[input][pointer]") {
  OkInjectedPointer pointer;
  pointer.button(-1, true);
  pointer.button(OkInjectedPointer::BUTTONS, true);
  REQUIRE_FALSE(pointer.pending());
  REQUIRE_FALSE(pointer.down(-1));
  REQUIRE_FALSE(pointer.down(OkInjectedPointer::BUTTONS));
}

// THE DRIVE: whether the injected pointer is speaking for itself right
// now, on an explicit clock. It goes quiet a while after the last call --
// but never with a button held, or an application feeding it into its
// interface would stop on a button that is down and leave it stuck there,
// or split a slow drag in two.

TEST_CASE("The drive goes quiet a while after the last call",
          "[input][pointer][drive]") {
  OkInjectedPointer pointer;
  REQUIRE_FALSE(pointer.driving(0.0));
  pointer.touch(10.0);
  REQUIRE(pointer.driving(10.0));
  REQUIRE(pointer.driving(10.0 + OkInjectedPointer::DRIVE_SECONDS * 0.5));
  REQUIRE_FALSE(pointer.driving(10.0 + OkInjectedPointer::DRIVE_SECONDS));
}

TEST_CASE("A held button keeps the drive alive until it is let go",
          "[input][pointer][drive]") {
  OkInjectedPointer pointer;
  pointer.touch(0.0);
  pointer.button(0, true);
  frame(pointer);
  REQUIRE(pointer.down(0));
  const double later = OkInjectedPointer::DRIVE_SECONDS * 10.0;
  REQUIRE(pointer.driving(later));
  frame(pointer);
  pointer.button(0, false);
  REQUIRE_FALSE(pointer.driving(later));
}

TEST_CASE("Input still waiting keeps the drive alive",
          "[input][pointer][drive]") {
  OkInjectedPointer pointer;
  pointer.touch(0.0);
  pointer.moveTo(4.0, 4.0);
  pointer.button(0, true);
  REQUIRE(pointer.pending());
  REQUIRE(pointer.driving(OkInjectedPointer::DRIVE_SECONDS * 10.0));
}

TEST_CASE("Ending the drive lets every injected button go",
          "[input][pointer][drive]") {
  OkInjectedPointer pointer;
  pointer.touch(0.0);
  pointer.button(2, true);
  frame(pointer);
  REQUIRE(pointer.down(2));
  pointer.end();
  REQUIRE_FALSE(pointer.driving(0.0));
  REQUIRE_FALSE(pointer.down(2));
  REQUIRE_FALSE(pointer.anyDown());
  REQUIRE_FALSE(pointer.pending());
}

TEST_CASE("Only a real move inside the window ends the drive",
          "[input][pointer]") {
  // A 100 x 80 window.
  REQUIRE(OkInjectedPointer::physicalMoveEnds(10.0, 10.0, true, 12.0, 10.0, 100,
                                              80, true));
  // Nothing reported before: a move into the window counts.
  REQUIRE(OkInjectedPointer::physicalMoveEnds(10.0, 10.0, false, 0.0, 0.0, 100,
                                              80, true));
  // The same place again is no move.
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(10.0, 10.0, true, 10.0,
                                                    10.0, 100, 80, true));
  // The mouse moving over another window or the desktop, which macOS
  // reports to the focused window, left, right, above and below it.
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(-5.0, 10.0, true, -6.0,
                                                    10.0, 100, 80, true));
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(100.0, 10.0, true, 99.0,
                                                    10.0, 100, 80, true));
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(10.0, -1.0, true, 10.0,
                                                    -2.0, 100, 80, true));
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(10.0, 80.0, true, 10.0,
                                                    81.0, 100, 80, true));
  // No window size known: nothing is inside it.
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(10.0, 10.0, true, 12.0,
                                                    10.0, 0, 0, true));
  // GLFW not saying the cursor is over the window (another window in
  // front of it): no move of the person's in it, wherever the place.
  REQUIRE_FALSE(OkInjectedPointer::physicalMoveEnds(10.0, 10.0, true, 12.0,
                                                    10.0, 100, 80, false));
}
