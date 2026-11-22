// tests/ok-skeleton-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <limits>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;

// A skeleton is arithmetic: where each bone ends up for a set of local
// rotations. These tests hold that arithmetic to hand-worked numbers.

namespace {

  const float CLOSE   = 1e-5f;
  const float HALF_PI = 1.57079632679f;

  glm::quat identity() {
    return OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  }

  glm::quat aroundZ(float angle) {
    return glm::angleAxis(angle, glm::vec3(0.0f, 0.0f, 1.0f));
  }

  // A three-bone arm: a root at (0, 1, 0), an upper bone one unit along
  // +x and a lower bone one unit further.
  OkSkeleton arm() {
    OkSkeleton skeleton;
    skeleton.addBone("root", -1, glm::vec3(0.0f, 1.0f, 0.0f), identity());
    skeleton.addBone("upper", 0, glm::vec3(1.0f, 0.0f, 0.0f), identity());
    skeleton.addBone("lower", 1, glm::vec3(1.0f, 0.0f, 0.0f), identity());
    return skeleton;
  }

  glm::vec3 positionOf(const glm::mat4 &matrix) {
    return glm::vec3(matrix[3]);
  }

}  // namespace

TEST_CASE("Bones are added parents first and found by name", "[skeleton]") {
  OkSkeleton skeleton = arm();
  REQUIRE(skeleton.getBoneCount() == 3);
  REQUIRE(skeleton.findBone("upper") == 1);
  REQUIRE(skeleton.findBone("missing") == -1);
  REQUIRE(skeleton.getBone(2).parent == 1);
  REQUIRE(skeleton.getBone(0).parent == -1);
  // Out of range answers an empty bone rather than reading past the end.
  REQUIRE(skeleton.getBone(7).name.empty());
}

TEST_CASE("A bone with a bad parent, a duplicate or no name is refused",
          "[skeleton]") {
  OkSkeleton skeleton = arm();
  REQUIRE(skeleton.addBone("later", 5, glm::vec3(0.0f), identity()) == -1);
  REQUIRE(skeleton.addBone("upper", 0, glm::vec3(0.0f), identity()) == -1);
  REQUIRE(skeleton.addBone("", 0, glm::vec3(0.0f), identity()) == -1);
  REQUIRE(skeleton.addBone("zero", 0, glm::vec3(0.0f),
                           OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 0.0f)) == -1);
  REQUIRE(skeleton.getBoneCount() == 3);
}

TEST_CASE("A bone with a non-finite or zero-scale transform is refused",
          "[skeleton]") {
  OkSkeleton skeleton = arm();
  float      inf      = std::numeric_limits<float>::infinity();
  float      nan      = std::numeric_limits<float>::quiet_NaN();
  REQUIRE(skeleton.addBone("t", 0, glm::vec3(inf, 0.0f, 0.0f), identity()) ==
          -1);
  REQUIRE(skeleton.addBone("t", 0, glm::vec3(0.0f, nan, 0.0f), identity()) ==
          -1);
  REQUIRE(skeleton.addBone("r", 0, glm::vec3(0.0f),
                           OkSkeleton::makeQuat(nan, 0.0f, 0.0f, 1.0f)) == -1);
  REQUIRE(skeleton.addBone("r", 0, glm::vec3(0.0f),
                           OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, inf)) == -1);
  REQUIRE(skeleton.addBone("s", 0, glm::vec3(0.0f), identity(),
                           glm::vec3(1.0f, inf, 1.0f)) == -1);
  REQUIRE(skeleton.addBone("s", 0, glm::vec3(0.0f), identity(),
                           glm::vec3(1.0f, 1.0f, 0.0f)) == -1);
  REQUIRE(skeleton.getBoneCount() == 3);
}

TEST_CASE("The rest pose puts every bone where the hierarchy says",
          "[skeleton]") {
  OkSkeleton             skeleton = arm();
  std::vector<glm::mat4> world;
  REQUIRE(skeleton.worldTransforms(skeleton.restPose(), &world));
  REQUIRE(world.size() == 3);
  REQUIRE_THAT(positionOf(world[1]).x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(positionOf(world[2]).x, WithinAbs(2.0f, CLOSE));
  REQUIRE_THAT(positionOf(world[2]).y, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("A local rotation turns everything below the bone", "[skeleton]") {
  OkSkeleton skeleton = arm();
  OkPose     pose     = skeleton.restPose();
  pose.rotations[1]   = aroundZ(HALF_PI);
  std::vector<glm::mat4> world;
  REQUIRE(skeleton.worldTransforms(pose, &world));
  // The upper bone turns where it stands; the lower one swings up.
  REQUIRE_THAT(positionOf(world[1]).x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(positionOf(world[1]).y, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(positionOf(world[2]).x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(positionOf(world[2]).y, WithinAbs(2.0f, CLOSE));
}

TEST_CASE("The root's translation moves the whole skeleton", "[skeleton]") {
  OkSkeleton skeleton  = arm();
  OkPose     pose      = skeleton.restPose();
  pose.translations[0] = glm::vec3(5.0f, 1.0f, 0.0f);
  std::vector<glm::mat4> world;
  REQUIRE(skeleton.worldTransforms(pose, &world));
  REQUIRE_THAT(positionOf(world[2]).x, WithinAbs(7.0f, CLOSE));
}

TEST_CASE("A rest scale on a parent scales its children's offsets",
          "[skeleton]") {
  // What an armature exported in centimetres looks like: a root scaled
  // 100 and children a hundredth of a unit apart.
  OkSkeleton skeleton;
  skeleton.addBone("armature", -1, glm::vec3(0.0f), identity(),
                   glm::vec3(100.0f));
  skeleton.addBone("hand", 0, glm::vec3(0.01f, 0.0f, 0.0f), identity());
  std::vector<glm::mat4> world;
  REQUIRE(skeleton.worldTransforms(skeleton.restPose(), &world));
  REQUIRE_THAT(positionOf(world[1]).x, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("A pose of the wrong size is refused", "[skeleton]") {
  OkSkeleton skeleton = arm();
  OkPose     pose     = skeleton.restPose();
  pose.rotations.pop_back();
  std::vector<glm::mat4> world;
  REQUIRE_FALSE(skeleton.worldTransforms(pose, &world));
}

TEST_CASE("compose and decompose are inverses", "[skeleton]") {
  glm::vec3 translation(1.0f, 2.0f, 3.0f);
  glm::quat rotation =
      glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f)));
  glm::vec3 scale(2.0f, 3.0f, 4.0f);
  glm::mat4 matrix = OkSkeleton::compose(translation, rotation, scale);

  glm::vec3 t(0.0f);
  glm::quat r = identity();
  glm::vec3 s(0.0f);
  OkSkeleton::decompose(matrix, &t, &r, &s);
  REQUIRE_THAT(t.x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(t.y, WithinAbs(2.0f, CLOSE));
  REQUIRE_THAT(t.z, WithinAbs(3.0f, CLOSE));
  REQUIRE_THAT(s.x, WithinAbs(2.0f, CLOSE));
  REQUIRE_THAT(s.y, WithinAbs(3.0f, CLOSE));
  REQUIRE_THAT(s.z, WithinAbs(4.0f, CLOSE));
  // q and -q are the same rotation.
  REQUIRE_THAT(std::fabs(glm::dot(r, rotation)), WithinAbs(1.0f, CLOSE));
}

TEST_CASE("decompose gives a mirrored matrix a negative x scale",
          "[skeleton]") {
  glm::quat rotation =
      glm::angleAxis(0.4f, glm::normalize(glm::vec3(0.0f, 1.0f, 1.0f)));
  glm::mat4 matrix = OkSkeleton::compose(glm::vec3(0.0f), rotation,
                                         glm::vec3(-1.0f, 1.0f, 1.0f));

  glm::vec3 t(9.0f);
  glm::quat r = identity();
  glm::vec3 s(0.0f);
  OkSkeleton::decompose(matrix, &t, &r, &s);
  REQUIRE_THAT(s.x, WithinAbs(-1.0f, CLOSE));
  REQUIRE_THAT(s.y, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(s.z, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(std::fabs(glm::dot(r, rotation)), WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(t.x, WithinAbs(0.0f, CLOSE));
}

TEST_CASE("compose scales, then turns, then moves", "[skeleton]") {
  glm::mat4 matrix =
      OkSkeleton::compose(glm::vec3(1.0f, 0.0f, 0.0f), aroundZ(HALF_PI),
                          glm::vec3(2.0f, 1.0f, 1.0f));
  glm::vec4 moved = matrix * glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
  // (1,0,0) scaled to (2,0,0), turned to (0,2,0), moved to (1,2,0).
  REQUIRE_THAT(moved.x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(moved.y, WithinAbs(2.0f, CLOSE));
  REQUIRE_THAT(moved.z, WithinAbs(0.0f, CLOSE));
}

TEST_CASE("makeQuat takes x, y, z, w in that order", "[skeleton]") {
  glm::quat q = OkSkeleton::makeQuat(0.1f, 0.2f, 0.3f, 0.9f);
  REQUIRE(q.x == 0.1f);
  REQUIRE(q.y == 0.2f);
  REQUIRE(q.z == 0.3f);
  REQUIRE(q.w == 0.9f);
}
