// tests/ok-clip-test.cpp
#include "okinawa/animation/clip.hpp"
#include "okinawa/animation/skeleton.hpp"
#include <algorithm>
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

  // How far a rotation turns, whatever its axis.
  float angleOf(const glm::quat &q) {
    return 2.0f * std::acos(std::min(std::fabs(q.w), 1.0f));
  }

  // Two frames at 10 fps: the root slides from x = 0 to x = 2 while the
  // arm turns a quarter turn about z.
  OkClip slide(bool loop) {
    OkClip                   clip;
    std::vector<std::string> names;
    names.push_back("root");
    names.push_back("arm");
    clip.setBoneNames(names);
    clip.setFps(10.0f);
    clip.setLoop(loop);
    std::vector<glm::quat> first;
    first.push_back(identity());
    first.push_back(identity());
    std::vector<glm::quat> second;
    second.push_back(identity());
    second.push_back(aroundZ(HALF_PI));
    clip.addFrame(glm::vec3(0.0f, 0.0f, 0.0f), first);
    clip.addFrame(glm::vec3(2.0f, 0.0f, 0.0f), second);
    return clip;
  }

}  // namespace

TEST_CASE("A clip knows its frames and how long it lasts", "[clip]") {
  OkClip looping = slide(true);
  REQUIRE(looping.getFrameCount() == 2);
  // A loop also spends a frame going from the last back to the first.
  REQUIRE_THAT(looping.getDuration(), WithinAbs(0.2f, CLOSE));
  REQUIRE_THAT(slide(false).getDuration(), WithinAbs(0.1f, CLOSE));
}

TEST_CASE("A frame of the wrong size is refused", "[clip]") {
  OkClip                 clip = slide(false);
  std::vector<glm::quat> one;
  one.push_back(identity());
  REQUIRE_FALSE(clip.addFrame(glm::vec3(0.0f), one));
  REQUIRE(clip.getFrameCount() == 2);
}

TEST_CASE("A frame with a zero or non-finite rotation or root is refused",
          "[clip]") {
  OkClip                 clip = slide(false);
  float                  inf  = std::numeric_limits<float>::infinity();
  float                  nan  = std::numeric_limits<float>::quiet_NaN();
  std::vector<glm::quat> zero;
  zero.push_back(identity());
  zero.push_back(OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 0.0f));
  REQUIRE_FALSE(clip.addFrame(glm::vec3(0.0f), zero));
  std::vector<glm::quat> notFinite;
  notFinite.push_back(OkSkeleton::makeQuat(nan, 0.0f, 0.0f, 1.0f));
  notFinite.push_back(identity());
  REQUIRE_FALSE(clip.addFrame(glm::vec3(0.0f), notFinite));
  std::vector<glm::quat> fine;
  fine.push_back(identity());
  fine.push_back(identity());
  REQUIRE_FALSE(clip.addFrame(glm::vec3(0.0f, inf, 0.0f), fine));
  REQUIRE_FALSE(clip.addFrame(glm::vec3(nan, 0.0f, 0.0f), fine));
  REQUIRE(clip.getFrameCount() == 2);
}

TEST_CASE("Sampling between two frames interpolates", "[clip]") {
  OkClip        clip = slide(false);
  OkClip::Frame frame;
  REQUIRE(clip.sample(0.05f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(angleOf(frame.rotations[1]), WithinAbs(HALF_PI * 0.5f, CLOSE));
}

TEST_CASE("Sampling on a frame returns that frame", "[clip]") {
  OkClip        clip = slide(false);
  OkClip::Frame frame;
  REQUIRE(clip.sample(0.1f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(2.0f, CLOSE));
}

TEST_CASE("A clip that does not loop holds its ends", "[clip]") {
  OkClip        clip = slide(false);
  OkClip::Frame frame;
  REQUIRE(clip.sample(-1.0f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(0.0f, CLOSE));
  REQUIRE(clip.sample(5.0f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(2.0f, CLOSE));
}

TEST_CASE("A looping clip wraps from the last frame to the first", "[clip]") {
  OkClip        clip = slide(true);
  OkClip::Frame frame;
  // Halfway from the second frame back to the first.
  REQUIRE(clip.sample(0.15f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(angleOf(frame.rotations[1]), WithinAbs(HALF_PI * 0.5f, CLOSE));
  REQUIRE(clip.sample(0.2f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(0.0f, CLOSE));
  // Negative time runs the loop backwards.
  REQUIRE(clip.sample(-0.05f, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("Rotations take the short way round", "[clip]") {
  // q and -q are the same orientation; a long-way slerp between them
  // would spin a full turn on the way.
  OkClip                   clip;
  std::vector<std::string> names;
  names.push_back("root");
  clip.setBoneNames(names);
  std::vector<glm::quat> plus;
  plus.push_back(identity());
  std::vector<glm::quat> minus;
  minus.push_back(OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, -1.0f));
  clip.addFrame(glm::vec3(0.0f), plus);
  clip.addFrame(glm::vec3(0.0f), minus);
  OkClip::Frame frame;
  REQUIRE(clip.sample(0.5f / clip.getFps(), &frame));
  REQUIRE_THAT(angleOf(frame.rotations[0]), WithinAbs(0.0f, CLOSE));
}

TEST_CASE("An empty clip samples nothing", "[clip]") {
  OkClip        clip;
  OkClip::Frame frame;
  REQUIRE_FALSE(clip.sample(0.0f, &frame));
  REQUIRE(clip.getDuration() == 0.0f);
}

TEST_CASE("setFps ignores what is not a rate", "[clip]") {
  OkClip clip = slide(false);
  clip.setFps(0.0f);
  clip.setFps(-3.0f);
  REQUIRE(clip.getFps() == 10.0f);
}

TEST_CASE("sampleFor puts the clip's bones on a skeleton by name", "[clip]") {
  OkSkeleton skeleton;
  skeleton.addBone("root", -1, glm::vec3(0.0f, 1.0f, 0.0f), identity());
  skeleton.addBone("other", 0, glm::vec3(0.0f, 1.0f, 0.0f), aroundZ(0.3f));
  skeleton.addBone("arm", 0, glm::vec3(1.0f, 0.0f, 0.0f), identity());
  OkClip clip = slide(false);
  OkPose pose;
  REQUIRE(clip.sampleFor(skeleton, 0.1f, &pose));
  REQUIRE(pose.rotations.size() == 3);
  // The clip's first bone takes the root translation...
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(2.0f, CLOSE));
  // ...its other bones only their rotation...
  REQUIRE_THAT(angleOf(pose.rotations[2]), WithinAbs(HALF_PI, CLOSE));
  REQUIRE_THAT(pose.translations[2].x, WithinAbs(1.0f, CLOSE));
  // ...and a bone the clip does not name stays at rest.
  REQUIRE_THAT(angleOf(pose.rotations[1]), WithinAbs(0.3f, CLOSE));
}
