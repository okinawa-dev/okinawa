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
