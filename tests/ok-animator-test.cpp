// tests/ok-animator-test.cpp
#include "okinawa/animation/animator.hpp"
#include "okinawa/animation/clip.hpp"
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

namespace {

  const float CLOSE   = 1e-4f;
  const float HALF_PI = 1.57079632679f;

  glm::quat identity() {
    return OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  }

  glm::quat aroundZ(float angle) {
    return glm::angleAxis(angle, glm::vec3(0.0f, 0.0f, 1.0f));
  }

  float angleOf(const glm::quat &q) {
    return 2.0f * std::acos(std::min(std::fabs(q.w), 1.0f));
  }

  OkSkeleton twoBones() {
    OkSkeleton skeleton;
    skeleton.addBone("root", -1, glm::vec3(0.0f, 1.0f, 0.0f), identity());
    skeleton.addBone("arm", 0, glm::vec3(1.0f, 0.0f, 0.0f), identity());
    return skeleton;
  }

  // Two frames at 10 fps: the root slides from x = from to x = to while
  // the arm turns from 0 to `turn` about z.
  OkClip slide(float from, float to, float turn, bool loop) {
    OkClip                   clip;
    std::vector<std::string> names;
    names.push_back("root");
    names.push_back("arm");
    clip.setBoneNames(names);
    clip.setFps(10.0f);
    clip.setLoop(loop);
    std::vector<glm::quat> first(2, identity());
    std::vector<glm::quat> second(2, identity());
    second[1] = aroundZ(turn);
    clip.addFrame(glm::vec3(from, 0.0f, 0.0f), first);
    clip.addFrame(glm::vec3(to, 0.0f, 0.0f), second);
    return clip;
  }

  float rootX(const OkAnimator &animator) {
    OkPose pose;
    REQUIRE(animator.getPose(&pose));
    return pose.translations[0].x;
  }

}  // namespace

TEST_CASE("sampleFor loops or holds a clip whatever its own loop flag",
          "[animator]") {
  OkSkeleton skeleton = twoBones();
  OkPose     pose;
  // A clip that does not loop lasts 0.1 s: looped, 0.15 s is 0.05 s.
  OkClip once = slide(0.0f, 2.0f, HALF_PI, false);
  REQUIRE(once.sampleFor(skeleton, 0.15f, true, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(1.0f, CLOSE));
  REQUIRE(once.sampleFor(skeleton, 0.15f, false, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(2.0f, CLOSE));
  REQUIRE(once.sampleFor(skeleton, -0.05f, true, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(1.0f, CLOSE));
  // A looping clip lasts 0.2 s: held, it stops on its last frame rather
  // than going back to its first.
  OkClip looping = slide(0.0f, 2.0f, HALF_PI, true);
  REQUIRE(looping.sampleFor(skeleton, 0.15f, true, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(1.0f, CLOSE));
  REQUIRE(looping.sampleFor(skeleton, 0.25f, false, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(2.0f, CLOSE));
  REQUIRE(looping.sampleFor(skeleton, -1.0f, false, &pose));
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(0.0f, CLOSE));
  OkClip empty;
  REQUIRE_FALSE(empty.sampleFor(skeleton, 0.0f, true, &pose));
}

TEST_CASE("Two poses blend: translations in a line, rotations on the "
          "short arc",
          "[animator]") {
  OkSkeleton skeleton = twoBones();
  OkPose     from     = skeleton.restPose();
  OkPose     to       = skeleton.restPose();
  to.translations[0]  = glm::vec3(4.0f, 1.0f, 0.0f);
  to.rotations[1]     = aroundZ(HALF_PI);
  OkPose out;
  REQUIRE(OkSkeleton::blend(from, to, 0.5f, &out));
  REQUIRE_THAT(out.translations[0].x, WithinAbs(2.0f, CLOSE));
  REQUIRE_THAT(angleOf(out.rotations[1]), WithinAbs(HALF_PI * 0.5f, CLOSE));
  REQUIRE(OkSkeleton::blend(from, to, 0.0f, &out));
  REQUIRE_THAT(out.translations[0].x, WithinAbs(0.0f, CLOSE));
  // Outside 0..1 the weight is held at its ends.
  REQUIRE(OkSkeleton::blend(from, to, 3.0f, &out));
  REQUIRE_THAT(out.translations[0].x, WithinAbs(4.0f, CLOSE));
  // The same turn written as -q is no turn at all, not a full one.
  OkPose flipped       = from;
  flipped.rotations[1] = -from.rotations[1];
  REQUIRE(OkSkeleton::blend(from, flipped, 0.5f, &out));
  REQUIRE_THAT(angleOf(out.rotations[1]), WithinAbs(0.0f, CLOSE));
  // Poses of different skeletons do not blend.
  OkPose shorter = from;
  shorter.rotations.pop_back();
  shorter.translations.pop_back();
  REQUIRE_FALSE(OkSkeleton::blend(from, shorter, 0.5f, &out));
}

TEST_CASE("An animator plays a clip and stands at rest without one",
          "[animator]") {
  OkAnimator animator;
  OkPose     pose;
  REQUIRE_FALSE(animator.getPose(&pose));  // no skeleton yet
  animator.setSkeleton(twoBones());
  REQUIRE(animator.getPose(&pose));
  REQUIRE_THAT(pose.translations[0].y, WithinAbs(1.0f, CLOSE));
  REQUIRE_FALSE(animator.play(nullptr, true, 0.0f));

  OkClip once = slide(0.0f, 2.0f, HALF_PI, false);
  REQUIRE(animator.play(&once, false, 0.0f));
  REQUIRE(animator.getClip() == &once);
  REQUIRE_THAT(rootX(animator), WithinAbs(0.0f, CLOSE));
  animator.update(0.05f);
  REQUIRE_THAT(animator.getTime(), WithinAbs(0.05f, CLOSE));
  REQUIRE_THAT(rootX(animator), WithinAbs(1.0f, CLOSE));
  REQUIRE_FALSE(animator.isFinished());
  animator.update(0.1f);
  REQUIRE(animator.isFinished());
  REQUIRE_THAT(rootX(animator), WithinAbs(2.0f, CLOSE));
  // Time that is not time is ignored.
  animator.update(-1.0f);
  animator.update(std::numeric_limits<float>::quiet_NaN());
  REQUIRE_THAT(rootX(animator), WithinAbs(2.0f, CLOSE));

  // Looped, the time wraps and the clip never finishes.
  REQUIRE(animator.play(&once, true, 0.0f));
  animator.update(0.15f);
  REQUIRE_FALSE(animator.isFinished());
  REQUIRE_THAT(animator.getTime(), WithinAbs(0.05f, CLOSE));
  REQUIRE_THAT(rootX(animator), WithinAbs(1.0f, CLOSE));
  animator.stop();
  REQUIRE(animator.getClip() == nullptr);
  REQUIRE_THAT(rootX(animator), WithinAbs(0.0f, CLOSE));
}

TEST_CASE("An animator crossfades from one clip to the next", "[animator]") {
  OkAnimator animator;
  animator.setSkeleton(twoBones());
  // The first clip holds the root at x = 10, the second at x = 20.
  OkClip first  = slide(10.0f, 10.0f, 0.0f, false);
  OkClip second = slide(20.0f, 20.0f, HALF_PI, false);
  REQUIRE(animator.play(&first, true, 0.0f));
  animator.update(0.03f);
  REQUIRE(animator.play(&second, false, 0.2f));
  REQUIRE(animator.isFading());
  REQUIRE_THAT(rootX(animator), WithinAbs(10.0f, CLOSE));
  animator.update(0.05f);
  // A quarter of the way through the fade.
  REQUIRE_THAT(rootX(animator), WithinAbs(12.5f, CLOSE));
  OkPose pose;
  REQUIRE(animator.getPose(&pose));
  // The second clip's arm is half way through its turn (0.05 of 0.1 s),
  // and a quarter of that shows.
  REQUIRE_THAT(angleOf(pose.rotations[1]), WithinAbs(HALF_PI * 0.125f, CLOSE));
  animator.update(0.05f);
  REQUIRE_THAT(rootX(animator), WithinAbs(15.0f, CLOSE));

  // A new clip in the middle of a fade starts from what is showing.
  OkClip third = slide(30.0f, 30.0f, 0.0f, true);
  REQUIRE(animator.play(&third, true, 0.1f));
  REQUIRE_THAT(rootX(animator), WithinAbs(15.0f, CLOSE));
  animator.update(0.05f);
  REQUIRE_THAT(rootX(animator), WithinAbs(22.5f, CLOSE));
  animator.update(0.05f);
  REQUIRE_FALSE(animator.isFading());
  REQUIRE_THAT(rootX(animator), WithinAbs(30.0f, CLOSE));

  // Fading in from nothing starts from the rest pose.
  animator.stop();
  REQUIRE(animator.play(&second, true, 0.1f));
  animator.update(0.05f);
  REQUIRE_THAT(rootX(animator), WithinAbs(10.0f, CLOSE));
}
