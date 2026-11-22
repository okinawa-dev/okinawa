#include "okinawa/core/camera.hpp"
#include "okinawa/core/core.hpp"
#include "okinawa/item/billboard.hpp"
#include "okinawa/math/point.hpp"
#include "okinawa/math/rotation.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <glm/glm.hpp>

using Catch::Matchers::WithinAbs;

// facingRotation is the billboard's whole brain: the rotation it returns
// must map the local +Z axis onto the unit vector from `from` to `to`.
// (The quad itself needs a GL context, so only the math is tested here.)

static OkPoint plusZ(const OkRotation &rot) {
  return rot.transformPoint(OkPoint(0.0f, 0.0f, 1.0f));
}

TEST_CASE("OkBillboard facing rotation", "[billboard]") {
  SECTION("Camera straight ahead (+Z) keeps the identity") {
    OkRotation rot = OkBillboard::facingRotation(OkPoint(0.0f, 0.0f, 0.0f),
                                                 OkPoint(0.0f, 0.0f, 10.0f));
    OkPoint    z   = plusZ(rot);
    REQUIRE_THAT(z.x(), WithinAbs(0.0f, 0.0001f));
    REQUIRE_THAT(z.y(), WithinAbs(0.0f, 0.0001f));
    REQUIRE_THAT(z.z(), WithinAbs(1.0f, 0.0001f));
  }

  SECTION("Camera to the +X side") {
    OkRotation rot = OkBillboard::facingRotation(OkPoint(0.0f, 0.0f, 0.0f),
                                                 OkPoint(10.0f, 0.0f, 0.0f));
    OkPoint    z   = plusZ(rot);
    REQUIRE_THAT(z.x(), WithinAbs(1.0f, 0.0001f));
    REQUIRE_THAT(z.y(), WithinAbs(0.0f, 0.0001f));
    REQUIRE_THAT(z.z(), WithinAbs(0.0f, 0.0001f));
  }

  SECTION("Camera straight above (top-down view)") {
    OkRotation rot = OkBillboard::facingRotation(OkPoint(0.0f, 0.0f, 0.0f),
                                                 OkPoint(0.0f, 10.0f, 0.0f));
    OkPoint    z   = plusZ(rot);
    REQUIRE_THAT(z.x(), WithinAbs(0.0f, 0.0001f));
    REQUIRE_THAT(z.y(), WithinAbs(1.0f, 0.0001f));
    REQUIRE_THAT(z.z(), WithinAbs(0.0f, 0.0001f));
  }

  SECTION("Oblique camera, off-origin billboard") {
    OkPoint    from(5.0f, 2.0f, -3.0f);
    OkPoint    to(-7.0f, 14.0f, 9.0f);
    OkRotation rot = OkBillboard::facingRotation(from, to);
    OkPoint    z   = plusZ(rot);
    float      dx  = to.x() - from.x();
    float      dy  = to.y() - from.y();
    float      dz  = to.z() - from.z();
    float      dl  = std::sqrt(dx * dx + dy * dy + dz * dz);
    REQUIRE_THAT(z.x(), WithinAbs(dx / dl, 0.0001f));
    REQUIRE_THAT(z.y(), WithinAbs(dy / dl, 0.0001f));
    REQUIRE_THAT(z.z(), WithinAbs(dz / dl, 0.0001f));
  }

  SECTION("Degenerate (camera at the billboard) falls back to identity") {
    OkRotation rot = OkBillboard::facingRotation(OkPoint(1.0f, 2.0f, 3.0f),
                                                 OkPoint(1.0f, 2.0f, 3.0f));
    REQUIRE_THAT(rot.getPitch(), WithinAbs(0.0f, 0.0001f));
    REQUIRE_THAT(rot.getYaw(), WithinAbs(0.0f, 0.0001f));
  }
}

namespace {

  void requireNear(const OkPoint &got, const glm::vec3 &want) {
    REQUIRE_THAT(got.x(), WithinAbs(want.x, 1e-4));
    REQUIRE_THAT(got.y(), WithinAbs(want.y, 1e-4));
    REQUIRE_THAT(got.z(), WithinAbs(want.z, 1e-4));
  }

}  // namespace

TEST_CASE("OkBillboard under a turned parent faces the camera in the world",
          "[billboard]") {
  TestGLFWContext context;
  OkCore::clearCameras();
  OkCamera *camera = new OkCamera("billboard-view", 800, 600);
  camera->setPosition(4.0f, 6.0f, 10.0f);
  camera->setRotation(-0.4f, 0.7f, 0.0f);
  OkCore::addCamera(camera);

  // The parent somewhere, turned on two axes: the billboard's world
  // values are not its local ones.
  OkCamera rig("billboard-rig", 800, 600);
  rig.setPosition(-3.0f, 1.0f, 2.0f);
  rig.setRotation(0.3f, 1.2f, 0.0f);
  OkBillboard *board = new OkBillboard("board", 1.0f, 1.0f);
  board->attachTo(&rig);
  board->setPosition(0.5f, 0.0f, -1.0f);

  SECTION("Its +Z points back at the camera plane") {
    board->step(0.0f);
    glm::vec3 plusZ = glm::normalize(glm::vec3(board->getTransformMatrix()[2]));
    glm::vec3 back  = -camera->getRotation().getForwardVector().toVec3();
    requireNear(OkPoint(plusZ.x, plusZ.y, plusZ.z), back);
  }

  SECTION("The camera offset goes along the view ray, from the anchor") {
    OkPoint anchor = board->getPosition();
    board->setCameraOffset(1.0f);
    board->step(0.0f);
    glm::vec3 toCamera =
        glm::normalize(camera->getPosition().toVec3() - anchor.toVec3());
    glm::vec3 wanted = anchor.toVec3() + toCamera;
    requireNear(board->getPosition(), wanted);
    // Again: from the anchor, not piled on the last frame's offset.
    board->step(0.0f);
    requireNear(board->getPosition(), wanted);
    // The parent moves: the anchor goes with it, the offset is not
    // taken for a move of the billboard's own.
    rig.setPosition(-2.0f, 1.0f, 2.0f);
    OkPoint moved = OkPoint(anchor.x() + 1.0f, anchor.y(), anchor.z());
    board->step(0.0f);
    toCamera = glm::normalize(camera->getPosition().toVec3() - moved.toVec3());
    requireNear(board->getPosition(), moved.toVec3() + toCamera);
  }

  board->detachFromParent();
  delete board;
  OkCore::clearCameras();
}
