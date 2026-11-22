#include "okinawa/avatar/controllers/ground_controller.hpp"
#include "okinawa/avatar/controllers/pan_controller.hpp"
#include "okinawa/core/camera.hpp"
#include "okinawa/core/core.hpp"
#include "okinawa/input/input.hpp"
#include "okinawa/math/rotation.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cmath>

// The numbers here are fixture values, picked to be distinguishable rather
// than to mean anything.

// These exercise the pure ground-movement maths (no window/GL needed). They
// assert convention-independent invariants, so they don't depend on the exact
// forward direction a given yaw produces.

namespace {
  float mag2d(const OkGroundMove &m) {
    return std::sqrt(m.dx * m.dx + m.dz * m.dz);
  }
  bool near(float a, float b) {
    return std::fabs(a - b) < 1e-3f;
  }
}  // namespace

TEST_CASE("ground: no input produces no movement", "[avatar]") {
  OkInputState in;
  OkRotation   frame(0.0f, 0.0f, 0.0f);
  OkGroundMove m =
      OkGroundController::computeGroundMove(in, frame, 10.0f, 1.0f);
  CHECK_FALSE(m.moved);
  CHECK(m.dx == 0.0f);
  CHECK(m.dz == 0.0f);
}

TEST_CASE("ground: forward moves at speed * dt", "[avatar]") {
  OkInputState in;
  in.forward = true;
  OkRotation   frame(0.0f, 0.0f, 0.0f);
  OkGroundMove m =
      OkGroundController::computeGroundMove(in, frame, 10.0f, 0.5f);
  CHECK(m.moved);
  CHECK(near(mag2d(m), 5.0f));
}

TEST_CASE("ground: opposing inputs cancel out", "[avatar]") {
  OkInputState in;
  in.forward  = true;
  in.backward = true;
  OkRotation   frame(0.0f, 0.0f, 0.0f);
  OkGroundMove m =
      OkGroundController::computeGroundMove(in, frame, 10.0f, 1.0f);
  CHECK_FALSE(m.moved);
}

TEST_CASE("ground: strafing left and right are opposite", "[avatar]") {
  OkRotation   frame(0.0f, 0.0f, 0.0f);
  OkInputState r;
  r.strafeRight = true;
  OkInputState l;
  l.strafeLeft = true;
  OkGroundMove mr =
      OkGroundController::computeGroundMove(r, frame, 10.0f, 1.0f);
  OkGroundMove ml =
      OkGroundController::computeGroundMove(l, frame, 10.0f, 1.0f);
  CHECK(mr.moved);
  CHECK(ml.moved);
  CHECK(near(mr.dx, -ml.dx));
  CHECK(near(mr.dz, -ml.dz));
}

TEST_CASE("ground: diagonal movement is normalised (not faster)", "[avatar]") {
  OkInputState in;
  in.forward     = true;
  in.strafeRight = true;
  OkRotation   frame(0.0f, 0.0f, 0.0f);
  OkGroundMove m =
      OkGroundController::computeGroundMove(in, frame, 10.0f, 1.0f);
  CHECK(m.moved);
  CHECK(near(mag2d(m), 10.0f));
}

TEST_CASE("ground: under a turned parent the move and facing are world ones",
          "[avatar]") {
  // Cameras as plain nodes: they need no GL to be placed.
  OkCamera rig("ground-rig", 800, 600);
  rig.setPosition(10.0f, 0.0f, -4.0f);
  rig.setRotation(0.0f, 1.0f, 0.0f);
  OkCamera body("ground-body", 800, 600);
  body.attachTo(&rig);
  body.setPosition(1.0f, 0.0f, 2.0f);
  OkCamera view("ground-view", 800, 600);
  view.setRotation(-0.5f, 0.3f, 0.0f);

  OkGroundController controller(10.0f);
  controller.setReferenceCamera(&view);
  OkInputState in;
  in.forward          = true;
  in.strafeRight      = true;
  OkPoint      before = body.getPosition();
  OkGroundMove m = OkGroundController::computeGroundMove(in, view.getRotation(),
                                                         10.0f, 0.5f);
  controller.update(500.0f, in, body);

  OkPoint after = body.getPosition();
  CHECK(near(after.x(), before.x() + m.dx));
  CHECK(near(after.y(), before.y()));
  CHECK(near(after.z(), before.z() + m.dz));
  OkRotation turned(0.0f, m.facingYaw, 0.0f);
  OkPoint    facing = body.getRotation().getForwardVector();
  OkPoint    wanted = turned.getForwardVector();
  CHECK(near(facing.x(), wanted.x()));
  CHECK(near(facing.y(), wanted.y()));
  CHECK(near(facing.z(), wanted.z()));

  // The nudge is straight up in the world too, whatever the parent.
  rig.setRotation(0.0f, 1.0f, 0.6f);
  before = body.getPosition();
  OkInputState up;
  up.moveUp = true;
  controller.update(500.0f, up, body);
  after = body.getPosition();
  CHECK(near(after.x(), before.x()));
  CHECK(near(after.y(), before.y() + 5.0f));
  CHECK(near(after.z(), before.z()));
  body.detachFromParent();
}

TEST_CASE("pan: under a turned parent the drag is a world one", "[avatar]") {
  OkCore::clearCameras();
  OkCamera *view = new OkCamera("pan-view", 800, 600);
  view->setRotation(-1.2f, 0.4f, 0.0f);
  OkCore::addCamera(view);
  OkCamera rig("pan-rig", 800, 600);
  rig.setPosition(3.0f, 0.0f, 3.0f);
  rig.setRotation(0.0f, -0.8f, 0.0f);
  OkCamera body("pan-body", 800, 600);
  body.attachTo(&rig);

  OkPanController controller(0.01f);
  OkInputState    in;
  in.panX        = 20.0f;
  OkPoint before = body.getPosition();
  controller.update(16.0f, in, body);
  OkPoint after = body.getPosition();
  // A drag to the right goes along the camera's right, on the ground.
  OkPoint right = view->getRotation().getRightVector();
  OkPoint ground(right.x(), 0.0f, right.z());
  ground       = ground.normalize();
  float expect = 0.01f * 10.0f * 20.0f;  // fallback view distance of 10
  CHECK(near(after.x(), before.x() + ground.x() * expect));
  CHECK(near(after.y(), before.y()));
  CHECK(near(after.z(), before.z() + ground.z() * expect));
  body.detachFromParent();
  OkCore::clearCameras();
}
