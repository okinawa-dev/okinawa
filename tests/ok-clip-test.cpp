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

TEST_CASE("A clip of one frame holds it at every time", "[clip]") {
  for (int pass = 0; pass < 2; pass++) {
    OkClip                   clip;
    std::vector<std::string> names;
    names.push_back("root");
    clip.setBoneNames(names);
    clip.setLoop(pass == 1);
    std::vector<glm::quat> rotations;
    rotations.push_back(aroundZ(0.5f));
    REQUIRE(clip.addFrame(glm::vec3(3.0f, 0.0f, 0.0f), rotations));
    OkClip::Frame frame;
    REQUIRE(clip.sample(-2.0f, &frame));
    REQUIRE_THAT(frame.root.x, WithinAbs(3.0f, CLOSE));
    REQUIRE(clip.sample(7.3f, &frame));
    REQUIRE_THAT(frame.root.x, WithinAbs(3.0f, CLOSE));
    REQUIRE_THAT(angleOf(frame.rotations[0]), WithinAbs(0.5f, CLOSE));
  }
}

TEST_CASE("A time that is not a number samples the first frame", "[clip]") {
  OkClip        clip = slide(true);
  OkClip::Frame frame;
  REQUIRE(clip.sample(std::numeric_limits<float>::quiet_NaN(), &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(0.0f, CLOSE));
  REQUIRE(clip.sample(std::numeric_limits<float>::infinity(), &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(0.0f, CLOSE));
}

TEST_CASE("A huge time still samples a frame", "[clip]") {
  // FLT_MAX * fps overflows a float to infinity; the clip must not cast
  // that (or the NaN fmod makes of it) to an index.
  float         huge = std::numeric_limits<float>::max();
  OkClip::Frame frame;
  OkClip        looping = slide(true);
  REQUIRE(looping.sample(huge, &frame));
  REQUIRE(std::isfinite(frame.root.x));
  REQUIRE(frame.root.x >= 0.0f);
  REQUIRE(frame.root.x <= 2.0f);
  REQUIRE(looping.sample(-huge, &frame));
  REQUIRE(std::isfinite(frame.root.x));
  OkClip held = slide(false);
  REQUIRE(held.sample(huge, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(2.0f, CLOSE));
  REQUIRE(held.sample(-huge, &frame));
  REQUIRE_THAT(frame.root.x, WithinAbs(0.0f, CLOSE));
}

TEST_CASE("sampleFor drops the root translation when the skeleton lacks the "
          "clip's root bone",
          "[clip]") {
  OkSkeleton skeleton;
  skeleton.addBone("hips", -1, glm::vec3(0.0f, 1.0f, 0.0f), identity());
  skeleton.addBone("arm", 0, glm::vec3(1.0f, 0.0f, 0.0f), identity());
  OkClip clip = slide(false);
  OkPose pose;
  REQUIRE(clip.sampleFor(skeleton, 0.1f, &pose));
  // No bone named "root": every translation stays at rest...
  REQUIRE_THAT(pose.translations[0].x, WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(pose.translations[0].y, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(pose.translations[1].x, WithinAbs(1.0f, CLOSE));
  // ...while the bones it does share still turn.
  REQUIRE_THAT(angleOf(pose.rotations[1]), WithinAbs(HALF_PI, CLOSE));
}

namespace {

  // Two frames at 10 fps that move every bone: the root rises from
  // y = 0 to y = 1 and the foot slides from x = 1 to x = 3.
  OkClip stride() {
    OkClip                   clip;
    std::vector<std::string> names;
    names.push_back("root");
    names.push_back("foot");
    clip.setBoneNames(names);
    clip.setFps(10.0f);
    std::vector<glm::quat> still(2, identity());
    std::vector<glm::vec3> first;
    first.push_back(glm::vec3(0.0f, 0.0f, 0.0f));
    first.push_back(glm::vec3(1.0f, 0.0f, 0.0f));
    std::vector<glm::vec3> second;
    second.push_back(glm::vec3(0.0f, 1.0f, 0.0f));
    second.push_back(glm::vec3(3.0f, 0.0f, 0.0f));
    clip.addFrame(first, still);
    clip.addFrame(second, still);
    return clip;
  }

}  // namespace

TEST_CASE("A clip can move every bone, not only its root", "[clip]") {
  OkClip clip = stride();
  REQUIRE(clip.getFrameCount() == 2);
  REQUIRE(clip.hasTranslations());
  REQUIRE_FALSE(slide(false).hasTranslations());
  // The root's translation is the first bone's.
  REQUIRE_THAT(clip.getFrame(1).root.y, WithinAbs(1.0f, CLOSE));
  REQUIRE(clip.getFrame(1).translations.size() == 2);
  OkClip::Frame frame;
  REQUIRE(clip.sample(0.05f, &frame));
  REQUIRE_THAT(frame.root.y, WithinAbs(0.5f, CLOSE));
  REQUIRE_THAT(frame.translations[1].x, WithinAbs(2.0f, CLOSE));

  OkSkeleton skeleton;
  skeleton.addBone("root", -1, glm::vec3(0.0f, 5.0f, 0.0f), identity());
  skeleton.addBone("foot", 0, glm::vec3(9.0f, 0.0f, 0.0f), identity());
  OkPose pose;
  REQUIRE(clip.sampleFor(skeleton, 0.05f, &pose));
  REQUIRE_THAT(pose.translations[0].y, WithinAbs(0.5f, CLOSE));
  REQUIRE_THAT(pose.translations[1].x, WithinAbs(2.0f, CLOSE));
}

TEST_CASE("A clip's frames are all of one kind", "[clip]") {
  OkClip                 clip = stride();
  std::vector<glm::quat> still(2, identity());
  // A root-only frame does not join frames that move every bone...
  REQUIRE_FALSE(clip.addFrame(glm::vec3(0.0f), still));
  // ...nor the other way round.
  OkClip                 rootOnly = slide(false);
  std::vector<glm::vec3> moves(2, glm::vec3(0.0f));
  REQUIRE_FALSE(rootOnly.addFrame(moves, still));
  // One translation a bone, every one finite.
  std::vector<glm::vec3> short1(1, glm::vec3(0.0f));
  REQUIRE_FALSE(clip.addFrame(short1, still));
  std::vector<glm::vec3> bad(2, glm::vec3(0.0f));
  bad[1].x = std::numeric_limits<float>::quiet_NaN();
  REQUIRE_FALSE(clip.addFrame(bad, still));
  REQUIRE(clip.getFrameCount() == 2);
  // A new set of bones starts over, of either kind.
  std::vector<std::string> names(1, "root");
  clip.setBoneNames(names);
  REQUIRE_FALSE(clip.hasTranslations());
  REQUIRE(
      clip.addFrame(glm::vec3(1.0f), std::vector<glm::quat>(1, identity())));
}
