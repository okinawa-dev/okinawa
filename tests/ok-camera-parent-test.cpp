#include "okinawa/cameras/fixed_camera.hpp"
#include "okinawa/cameras/third_person_camera.hpp"
#include "okinawa/cameras/top_down_camera.hpp"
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

// A camera that follows a target places itself in the world. Attached to
// a parent (a vehicle, a rig), it must end up exactly where the same
// camera does unparented: the parent may not move or turn the view.

namespace {

  const float TOLERANCE = 1e-3f;
  const int   WIDTH     = 800;
  const int   HEIGHT    = 600;

  class Node : public OkObject {
  public:
    explicit Node(const std::string &name) : OkObject(name) {}

  protected:
    void drawSelf() override {}
    void stepSelf(float) override {}
    void updateTransformSelf() override {}
  };

  void requireSamePlacement(const OkCamera &parented, const OkCamera &free) {
    OkPoint a = parented.getPosition();
    OkPoint b = free.getPosition();
    REQUIRE_THAT(a.x(), WithinAbs(b.x(), TOLERANCE));
    REQUIRE_THAT(a.y(), WithinAbs(b.y(), TOLERANCE));
    REQUIRE_THAT(a.z(), WithinAbs(b.z(), TOLERANCE));
    glm::mat4 ra = parented.getRotation().getMatrix();
    glm::mat4 rb = free.getRotation().getMatrix();
    for (int column = 0; column < 3; column++) {
      for (int row = 0; row < 3; row++) {
        REQUIRE_THAT(ra[column][row], WithinAbs(rb[column][row], TOLERANCE));
      }
    }
  }

  // A parent moved and turned on two axes, so any local write shows.
  void placeParent(Node &parent) {
    parent.setPosition(10.0f, -3.0f, 7.0f);
    parent.setRotation(0.3f, glm::half_pi<float>(), 0.0f);
  }

}  // namespace

TEST_CASE("Following cameras under a parent end up where they do without one",
          "[camera][transform]") {
  Node parent("parent");
  placeParent(parent);
  Node target("target");
  target.setPosition(5.0f, 1.0f, -4.0f);

  SECTION("Fixed camera") {
    OkFixedCamera free("free", WIDTH, HEIGHT);
    OkFixedCamera parented("parented", WIDTH, HEIGHT);
    parented.attachTo(&parent);
    free.place(OkPoint(20.0f, 15.0f, 30.0f));
    parented.place(OkPoint(20.0f, 15.0f, 30.0f));
    // place() only moves it; it aims on the next update.
    REQUIRE_THAT(parented.getPosition().x(), WithinAbs(20.0f, TOLERANCE));
    REQUIRE_THAT(parented.getPosition().y(), WithinAbs(15.0f, TOLERANCE));
    REQUIRE_THAT(parented.getPosition().z(), WithinAbs(30.0f, TOLERANCE));
    free.updateForTarget(&target, 0.016f);
    parented.updateForTarget(&target, 0.016f);
    requireSamePlacement(parented, free);
  }

  SECTION("Top-down camera") {
    OkTopDownCamera free("free", WIDTH, HEIGHT);
    OkTopDownCamera parented("parented", WIDTH, HEIGHT);
    parented.attachTo(&parent);
    free.updateForTarget(&target, 0.016f);
    parented.updateForTarget(&target, 0.016f);
    requireSamePlacement(parented, free);
  }

  SECTION("Third-person camera") {
    OkThirdPersonCamera free("free", WIDTH, HEIGHT);
    OkThirdPersonCamera parented("parented", WIDTH, HEIGHT);
    parented.attachTo(&parent);
    free.setOrbit(40.0f, -25.0f, 12.0f);
    parented.setOrbit(40.0f, -25.0f, 12.0f);
    free.updateForTarget(&target, 0.016f);
    parented.updateForTarget(&target, 0.016f);
    requireSamePlacement(parented, free);
  }
}
