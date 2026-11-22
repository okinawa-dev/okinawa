#include "okinawa/core/camera.hpp"
#include "okinawa/core/object.hpp"
#include "okinawa/math/point.hpp"
#include "okinawa/math/rotation.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <string>

using Catch::Matchers::WithinAbs;

// Where a nested object says it is against where it is drawn.
//
// The two used to be answered by different arithmetic: the matrix an
// object is drawn with is parent x child, while the world rotation it
// reported combined the angles the other way round (child first), and
// the world position was built from that rotation with the parent's
// scale left out. One level down, under a parent turned on one axis and
// a child turned on another, the getters pointed somewhere the object
// was not drawn.

namespace {

  const float TOLERANCE = 1e-4f;

  class Node : public OkObject {
  public:
    explicit Node(const std::string &name) : OkObject(name) {}

  protected:
    void drawSelf() override {}
    void stepSelf(float) override {}
    void updateTransformSelf() override {}
  };

  void requireSameBasis(const glm::mat4 &rotation, const glm::mat4 &drawn) {
    for (int column = 0; column < 3; column++) {
      glm::vec3 axis = glm::normalize(glm::vec3(drawn[column]));
      for (int row = 0; row < 3; row++) {
        REQUIRE_THAT(rotation[column][row], WithinAbs(axis[row], TOLERANCE));
      }
    }
  }

  void requireSamePosition(const OkPoint &position, const glm::mat4 &drawn) {
    REQUIRE_THAT(position.x(), WithinAbs(drawn[3][0], TOLERANCE));
    REQUIRE_THAT(position.y(), WithinAbs(drawn[3][1], TOLERANCE));
    REQUIRE_THAT(position.z(), WithinAbs(drawn[3][2], TOLERANCE));
  }

  void requireSameDirection(const OkPoint &got, const glm::vec3 &expected) {
    REQUIRE_THAT(got.x(), WithinAbs(expected.x, TOLERANCE));
    REQUIRE_THAT(got.y(), WithinAbs(expected.y, TOLERANCE));
    REQUIRE_THAT(got.z(), WithinAbs(expected.z, TOLERANCE));
  }

}  // namespace

TEST_CASE("A nested object's world rotation and position are the ones it is "
          "drawn with",
          "[object][transform]") {
  Node parent("parent");
  Node child("child");
  Node grandchild("grandchild");
  child.attachTo(&parent);
  grandchild.attachTo(&child);

  parent.setRotation(0.0f, glm::half_pi<float>(), 0.0f);    // yaw 90
  child.setRotation(glm::quarter_pi<float>(), 0.0f, 0.0f);  // pitch 45
  child.setPosition(0.0f, 0.0f, 1.0f);
  grandchild.setPosition(0.0f, 0.0f, 1.0f);

  SECTION("Unscaled parent") {
    requireSameBasis(child.getRotation().getMatrix(),
                     child.getTransformMatrix());
    requireSamePosition(child.getPosition(), child.getTransformMatrix());
    requireSameBasis(grandchild.getRotation().getMatrix(),
                     grandchild.getTransformMatrix());
    requireSamePosition(grandchild.getPosition(),
                        grandchild.getTransformMatrix());

    // The numbers the probe found, so the matrix itself is pinned too:
    // forward (column 2) of the child turns to +X and tips down.
    glm::mat4 drawn = child.getTransformMatrix();
    REQUIRE_THAT(drawn[2][0], WithinAbs(0.7071f, TOLERANCE));
    REQUIRE_THAT(drawn[2][1], WithinAbs(-0.7071f, TOLERANCE));
    REQUIRE_THAT(grandchild.getPosition().x(), WithinAbs(1.7071f, TOLERANCE));
    REQUIRE_THAT(grandchild.getPosition().y(), WithinAbs(-0.7071f, TOLERANCE));
  }

  SECTION("Uniformly scaled parent") {
    parent.setScaling(2.0f, 2.0f, 2.0f);
    requireSameBasis(grandchild.getRotation().getMatrix(),
                     grandchild.getTransformMatrix());
    requireSamePosition(child.getPosition(), child.getTransformMatrix());
    requireSamePosition(grandchild.getPosition(),
                        grandchild.getTransformMatrix());
    REQUIRE_THAT(grandchild.getPosition().x(), WithinAbs(3.4142f, TOLERANCE));
  }

  SECTION("Unevenly scaled parent: the position still follows the matrix") {
    parent.setScaling(1.0f, 3.0f, 0.5f);
    requireSamePosition(child.getPosition(), child.getTransformMatrix());
    requireSamePosition(grandchild.getPosition(),
                        grandchild.getTransformMatrix());
  }

  SECTION("An unparented object keeps its own angles exactly") {
    REQUIRE(parent.getRotation() ==
            OkRotation(0.0f, glm::half_pi<float>(), 0.0f));
  }

  grandchild.detachFromParent();
  child.detachFromParent();
}

TEST_CASE("A camera under a rotated parent looks the way it is drawn",
          "[camera][transform]") {
  Node      rig("rig");
  OkCamera *camera = new OkCamera("nested", 800, 600);
  camera->setPerspective(45.0f, 0.1f, 100.0f);
  camera->attachTo(&rig);
  rig.setRotation(0.0f, glm::half_pi<float>(), 0.0f);
  camera->setRotation(glm::quarter_pi<float>(), 0.0f, 0.0f);
  camera->setPosition(0.0f, 0.0f, 1.0f);

  glm::mat4 drawn = camera->getTransformMatrix();
  // Forward is minus column 2 (the engine looks down -Z by default).
  glm::vec3 drawnForward = -glm::normalize(glm::vec3(drawn[2]));
  requireSameDirection(camera->getRotation().getForwardVector(), drawnForward);

  // The view sits where the camera is drawn and looks the same way.
  glm::mat4 eye = glm::inverse(camera->getView());
  REQUIRE_THAT(eye[3][0], WithinAbs(drawn[3][0], TOLERANCE));
  REQUIRE_THAT(eye[3][1], WithinAbs(drawn[3][1], TOLERANCE));
  REQUIRE_THAT(eye[3][2], WithinAbs(drawn[3][2], TOLERANCE));
  glm::vec3 viewForward = -glm::vec3(eye[2]);
  requireSameDirection(OkPoint(viewForward.x, viewForward.y, viewForward.z),
                       drawnForward);

  camera->detachFromParent();
  delete camera;
}

TEST_CASE("look() under a rotated parent turns the camera in the world",
          "[camera][transform]") {
  Node      rig("rig");
  OkCamera *camera = new OkCamera("nested", 800, 600);
  camera->setPerspective(45.0f, 0.1f, 100.0f);
  camera->attachTo(&rig);
  rig.setRotation(0.3f, glm::half_pi<float>(), 0.0f);
  camera->setRotation(0.2f, 0.1f, 0.0f);

  // Where look() should end, worked out in world angles: +yaw looks
  // right (yaw angle goes down), +pitch looks up.
  OkRotation before = camera->getRotation();
  OkRotation target(before.getPitch() + glm::radians(10.0f),
                    before.getYaw() - glm::radians(30.0f), before.getRoll());

  camera->look(30.0f, 10.0f);

  glm::vec3 wanted = target.getForwardVector().toVec3();
  requireSameDirection(camera->getRotation().getForwardVector(), wanted);
  glm::mat4 drawn        = camera->getTransformMatrix();
  glm::vec3 drawnForward = -glm::normalize(glm::vec3(drawn[2]));
  requireSameDirection(OkPoint(drawnForward.x, drawnForward.y, drawnForward.z),
                       wanted);

  camera->detachFromParent();
  delete camera;
}
