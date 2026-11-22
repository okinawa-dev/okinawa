#include "injected_pointer.hpp"

OkInjectedPointer::OkInjectedPointer() {
  _x     = 0.0;
  _y     = 0.0;
  _tailX = 0.0;
  _tailY = 0.0;
  _wheel = 0.0;
  _frame = 0;
  _until = 0.0;
  // Long enough ago that a press with no move before it is not held.
  _movedFrame = -SETTLE_FRAMES;
  for (int i = 0; i < BUTTONS; i++) {
    _down[i]       = false;
    _pressFrame[i] = 0;
  }
}

void OkInjectedPointer::place(double x, double y, long visible) {
  if (x != _x || y != _y) {
    _movedFrame = visible;
  }
  _x = x;
  _y = y;
}

void OkInjectedPointer::moveTo(double x, double y) {
  _tailX = x;
  _tailY = y;
  if (_queue.empty()) {
    // Between frames: the next frame is the first to see it.
    place(x, y, _frame + 1);
    return;
  }
  Event e;
  e.kind    = EVENT_MOVE;
  e.x       = x;
  e.y       = y;
  e.button  = 0;
  e.down    = false;
  e.notches = 0.0;
  _queue.push_back(e);
}

void OkInjectedPointer::moveBy(double dx, double dy) {
  moveTo(_tailX + dx, _tailY + dy);
}

void OkInjectedPointer::button(int button, bool down) {
  if (button < 0 || button >= BUTTONS) {
    return;
  }
  // A release with nothing waiting goes at once -- unless its press is
  // being seen this very frame, and then it waits for the next one.
  if (!down && _queue.empty() &&
      (!_down[button] || _frame > _pressFrame[button])) {
    _down[button] = false;
    return;
  }
  // A press always waits for frame(), which knows whether the pointer
  // has been seen where it is for long enough.
  Event e;
  e.kind    = EVENT_BUTTON;
  e.x       = 0.0;
  e.y       = 0.0;
  e.button  = button;
  e.down    = down;
  e.notches = 0.0;
  _queue.push_back(e);
}

void OkInjectedPointer::wheel(double notches) {
  if (_queue.empty()) {
    _wheel += notches;
    return;
  }
  Event e;
  e.kind    = EVENT_WHEEL;
  e.x       = 0.0;
  e.y       = 0.0;
  e.button  = 0;
  e.down    = false;
  e.notches = notches;
  _queue.push_back(e);
}

void OkInjectedPointer::frame() {
  _frame++;
  // At most one move or button change a frame: each has to be seen on
  // a frame of its own, or the frame shows only the last of them.
  while (!_queue.empty()) {
    Event e = _queue.front();
    if (e.kind == EVENT_WHEEL) {
      _wheel += e.notches;
      _queue.pop_front();
      continue;
    }
    if (e.kind == EVENT_MOVE) {
      place(e.x, e.y, _frame);
      _queue.pop_front();
      return;
    }
    if (e.down) {
      if (_frame - _movedFrame < SETTLE_FRAMES) {
        return;
      }
      _down[e.button]       = true;
      _pressFrame[e.button] = _frame;
    } else {
      // Its press, if any, was delivered on an earlier frame(): the
      // loop never delivers two button changes in one.
      _down[e.button] = false;
    }
    _queue.pop_front();
    return;
  }
}

void OkInjectedPointer::clear() {
  _queue.clear();
  _tailX = _x;
  _tailY = _y;
  for (int i = 0; i < BUTTONS; i++) {
    _down[i] = false;
  }
}

void OkInjectedPointer::touch(double now) {
  _until = now + DRIVE_SECONDS;
}

bool OkInjectedPointer::driving(double now) const {
  if (_until <= 0.0) {
    return false;
  }
  return now < _until || anyDown() || pending();
}

bool OkInjectedPointer::physicalMoveEnds(double x, double y, bool seen,
                                         double lastX, double lastY, int width,
                                         int height, bool hovered) {
  if (!hovered || (seen && x == lastX && y == lastY)) {
    return false;
  }
  return x >= 0.0 && y >= 0.0 && x < static_cast<double>(width) &&
         y < static_cast<double>(height);
}

void OkInjectedPointer::end() {
  _until = 0.0;
  clear();
}

bool OkInjectedPointer::anyDown() const {
  for (int i = 0; i < BUTTONS; i++) {
    if (_down[i]) {
      return true;
    }
  }
  return false;
}

double OkInjectedPointer::takeWheel() {
  double had = _wheel;
  _wheel     = 0.0;
  return had;
}
