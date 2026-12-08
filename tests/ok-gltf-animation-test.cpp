// tests/ok-gltf-animation-test.cpp
#include "okinawa/animation/clip.hpp"
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  const float CLOSE   = 1e-3f;
  const float HALF_PI = 1.57079632679f;

  bool mentions(const std::vector<std::string> &lines,
                const std::string              &part) {
    for (size_t i = 0; i < lines.size(); i++) {
      if (lines[i].find(part) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  float angleOf(const glm::quat &q) {
    return 2.0f * std::acos(std::min(std::fabs(q.w), 1.0f));
  }

  void requireNear(const glm::vec3 &got, float x, float y, float z) {
    REQUIRE_THAT(got.x, WithinAbs(x, CLOSE));
    REQUIRE_THAT(got.y, WithinAbs(y, CLOSE));
    REQUIRE_THAT(got.z, WithinAbs(z, CLOSE));
  }

  glm::vec3 boneAt(const OkSkeleton &skeleton, const OkPose &pose,
                   const std::string &bone) {
    std::vector<glm::mat4> world;
    REQUIRE(skeleton.worldTransforms(pose, &world));
    return glm::vec3(world[static_cast<size_t>(skeleton.findBone(bone))][3]);
  }

  /** @brief One channel: its sampler and where it points. */
  void addChannel(TestGltf *g, nlohmann::json *animation, int node,
                  const std::string &path, const std::vector<float> &times,
                  const std::vector<float> &values,
                  const std::string        &interpolation) {
    int            components = path == "rotation" ? 4 : 3;
    nlohmann::json sampler;
    sampler["input"]         = g->addFloats(times, "SCALAR", 1);
    sampler["output"]        = g->addFloats(values, components == 4 ? "VEC4"
                                                                    : "VEC3",
                                            components);
    sampler["interpolation"] = interpolation;
    (*animation)["samplers"].push_back(sampler);
    nlohmann::json channel;
    channel["sampler"]        = (*animation)["samplers"].size() - 1;
    channel["target"]["node"] = node;
    channel["target"]["path"] = path;
    (*animation)["channels"].push_back(channel);
  }

  nlohmann::json newAnimation(const std::string &name) {
    nlohmann::json animation;
    if (!name.empty()) {
      animation["name"] = name;
    }
    animation["samplers"] = nlohmann::json::array();
    animation["channels"] = nlohmann::json::array();
    return animation;
  }

  /**
   * @brief The T-pose rig (root, hand.r, handslot.r; node 4 the Body)
   *        with three animations:
   *
   * - "Armature|Wave", LINEAR over 1 s: the root rises 0.5 and hand.r
   *   turns a quarter turn about Z; Body (not a bone) is moved too and a
   *   scale key is on the hand, both to be listed, not imported.
   * - "Hop", STEP: the root at y = 0, 1 from 0.5 s, 0 again at 1.05 s.
   * - unnamed, CUBICSPLINE over 1 s: the root from y = 0 to y = 1 with
   *   flat tangents, so it eases in and out.
   */
  TestGltf animatedRig() {
    TestGltf       g = testTPoseRig();
    nlohmann::json animations = nlohmann::json::array();

    nlohmann::json     wave = newAnimation("Armature|Wave");
    std::vector<float> span = {0.0f, 1.0f};
    glm::quat          turn = glm::angleAxis(HALF_PI, glm::vec3(0, 0, 1));
    addChannel(&g, &wave, 1, "translation", span, {0, 0, 0, 0, 0.5f, 0},
               "LINEAR");
    addChannel(&g, &wave, 2, "rotation", span,
               {0, 0, 0, 1, turn.x, turn.y, turn.z, turn.w}, "LINEAR");
    addChannel(&g, &wave, 2, "scale", span, {1, 1, 1, 2, 2, 2}, "LINEAR");
    addChannel(&g, &wave, 4, "translation", span, {0, 0, 0, 5, 0, 0},
               "LINEAR");
    animations.push_back(wave);

    nlohmann::json hop = newAnimation("Hop");
    addChannel(&g, &hop, 1, "translation", {0.0f, 0.5f, 1.05f},
               {0, 0, 0, 0, 1, 0, 0, 0, 0}, "STEP");
    animations.push_back(hop);

    nlohmann::json curve = newAnimation("");
    // In-tangent, value, out-tangent for each key.
    addChannel(&g, &curve, 1, "translation", span,
               {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0},
               "CUBICSPLINE");
    animations.push_back(curve);

    g.doc["animations"] = animations;
    return g;
  }

  void importAnimated(const TestGltf &scene, OkGltfImporter::Result *result,
                      float fps) {
    std::string dir  = testFreshDir("gltf-animation");
    std::string path = dir + "/rig.glb";
    REQUIRE(scene.writeGlb(path));
    if (fps > 0.0f) {
      REQUIRE(OkGltfImporter::importFile(path, result, fps));
    } else {
      REQUIRE(OkGltfImporter::importFile(path, result));
    }
    REQUIRE(result->skinned);
    testRemoveDir(dir);
  }

  const OkSkeleton &skeletonOf(const OkGltfImporter::Result &result) {
    return dynamic_cast<OkSkinnedItem *>(result.item)->getSkeleton();
  }

}  // namespace

TEST_CASE("Animations come in as clips, named without the armature",
          "[gltf-animation]") {
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  importAnimated(animatedRig(), &result, 0.0f);
  REQUIRE(result.animations.size() == 3);
  REQUIRE(result.animations[0].name == "Wave");
  REQUIRE(result.animations[0].sourceName == "Armature|Wave");
  REQUIRE(result.animations[1].name == "Hop");
  REQUIRE(result.animations[2].name == "animation 2");
  REQUIRE(result.findAnimation("Wave") == 0);
  REQUIRE(result.findAnimation("Armature|Wave") == 0);
  REQUIRE(result.findAnimation("Hop") == 1);
  REQUIRE(result.findAnimation("Dance") == -1);
  // What was not imported is said.
  REQUIRE(mentions(result.unsupported, "scale"));
  REQUIRE(mentions(result.unsupported, "outside the skeleton"));
  REQUIRE_FALSE(mentions(result.unsupported, "animation(s) ignored"));

  // Every bone of the skeleton, in its order, at 30 frames a second.
  const OkSkeleton &skeleton = skeletonOf(result);
  const OkClip     &wave     = result.animations[0].clip;
  REQUIRE(wave.getBoneNames().size() ==
          static_cast<size_t>(skeleton.getBoneCount()));
  REQUIRE(wave.getBoneNames()[0] == skeleton.getBone(0).name);
  REQUIRE(wave.hasTranslations());
  REQUIRE_FALSE(wave.getLoop());
  REQUIRE(wave.getFrameCount() == 31);
  REQUIRE_THAT(wave.getFps(), WithinAbs(30.0f, CLOSE));
  REQUIRE_THAT(wave.getDuration(), WithinAbs(1.0f, CLOSE));
  delete result.item;
}

TEST_CASE("A LINEAR clip samples between its keys", "[gltf-animation]") {
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  importAnimated(animatedRig(), &result, 0.0f);
  const OkSkeleton &skeleton = skeletonOf(result);
  const OkClip     &wave     = result.animations[0].clip;
  OkPose            pose;
  REQUIRE(wave.sampleFor(skeleton, 0.5f, false, &pose));
  int hand = skeleton.findBone("hand.r");
  REQUIRE_THAT(angleOf(pose.rotations[static_cast<size_t>(hand)]),
               WithinAbs(HALF_PI * 0.5f, CLOSE));
  requireNear(boneAt(skeleton, pose, "root"), 0, 0.25f, 0);
  requireNear(boneAt(skeleton, pose, "hand.r"), 0.5f, 1.25f, 0);
  // handslot.r hangs 0.1 below the hand, turned with it.
  float s = std::sqrt(0.5f) * 0.1f;
  requireNear(boneAt(skeleton, pose, "handslot.r"), 0.5f + s, 1.25f - s, 0);
  // The end of the clip is the last key.
  REQUIRE(wave.sampleFor(skeleton, 5.0f, false, &pose));
  requireNear(boneAt(skeleton, pose, "root"), 0, 0.5f, 0);
  delete result.item;
}

TEST_CASE("STEP keys hold and a clip's length is kept exactly",
          "[gltf-animation]") {
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  importAnimated(animatedRig(), &result, 0.0f);
  const OkClip &hop = result.animations[1].clip;
  // 1.05 s is 31.5 frames at 30: 32 intervals, at a rate a little over.
  REQUIRE_THAT(hop.getDuration(), WithinAbs(1.05f, CLOSE));
  REQUIRE(hop.getFrameCount() == 33);
  REQUIRE(std::fabs(hop.getFps() - 30.0f) < 1.0f);
  int before = static_cast<int>(std::lround(0.4f * hop.getFps()));
  int after  = static_cast<int>(std::lround(0.6f * hop.getFps()));
  REQUIRE_THAT(hop.getFrame(before).root.y, WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(hop.getFrame(after).root.y, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(hop.getFrame(hop.getFrameCount() - 1).root.y,
               WithinAbs(0.0f, CLOSE));
  delete result.item;
}

TEST_CASE("CUBICSPLINE keys follow the curve", "[gltf-animation]") {
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  importAnimated(animatedRig(), &result, 0.0f);
  const OkClip &curve = result.animations[2].clip;
  OkClip::Frame frame;
  // Flat tangents: 3t^2 - 2t^3, so a quarter of the way is 0.15625.
  REQUIRE(curve.sample(0.25f, &frame));
  REQUIRE_THAT(frame.root.y, WithinAbs(0.15625f, 2e-3f));
  REQUIRE(curve.sample(0.5f, &frame));
  REQUIRE_THAT(frame.root.y, WithinAbs(0.5f, CLOSE));
  delete result.item;
}

TEST_CASE("The frame rate is the caller's", "[gltf-animation]") {
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  importAnimated(animatedRig(), &result, 10.0f);
  REQUIRE(result.animations[0].clip.getFrameCount() == 11);
  REQUIRE_THAT(result.animations[0].clip.getFps(), WithinAbs(10.0f, CLOSE));
  delete result.item;
}

TEST_CASE("A clip of a turned and scaled armature poses the bones where the "
          "file puts them",
          "[gltf-animation]") {
  // The Quaternius-shaped rig: armature turned and scaled 100, the spine
  // straight in the bind pose. The animation bends it a quarter turn
  // about Z by its end, the pose the file's nodes stand in.
  TestGLFWContext context;
  TestGltf        g     = testSkinnedScene(false, true);
  glm::quat       bend  = glm::angleAxis(HALF_PI, glm::vec3(0, 0, 1));
  nlohmann::json  bendy = newAnimation("Armature|Bend");
  addChannel(&g, &bendy, 3, "rotation", {0.0f, 1.0f},
             {0, 0, 0, 1, bend.x, bend.y, bend.z, bend.w}, "LINEAR");
  g.doc["animations"] = nlohmann::json::array({bendy});
  OkGltfImporter::Result result;
  importAnimated(g, &result, 0.0f);
  REQUIRE(result.animations.size() == 1);
  const OkSkeleton &skeleton = skeletonOf(result);
  const OkClip     &clip     = result.animations[0].clip;
  OkPose            pose;
  REQUIRE(clip.sampleFor(skeleton, 0.0f, false, &pose));
  requireNear(boneAt(skeleton, pose, "Spine_end"), 0, 1.5f, 0);
  REQUIRE(clip.sampleFor(skeleton, 1.0f, false, &pose));
  requireNear(boneAt(skeleton, pose, "Spine_end"), -0.5f, 1, 0);
  // The same as the file's own node pose.
  for (size_t b = 0; b < pose.rotations.size(); b++) {
    glm::quat a = pose.rotations[b];
    glm::quat n = result.nodePose.rotations[b];
    REQUIRE_THAT(std::fabs(glm::dot(a, n)), WithinAbs(1.0f, CLOSE));
    glm::vec3 t = pose.translations[b] - result.nodePose.translations[b];
    REQUIRE(glm::length(t) < CLOSE);
  }
  delete result.item;
}

TEST_CASE("Animations of a file with no skin are listed, not imported",
          "[gltf-animation]") {
  TestGLFWContext context;
  TestGltf        g;
  std::vector<float> pos = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  nlohmann::json     prim;
  prim["attributes"]["POSITION"] = g.addFloats(pos, "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({prim});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  nlohmann::json spin = newAnimation("Spin");
  addChannel(&g, &spin, 0, "translation", {0.0f, 1.0f}, {0, 0, 0, 1, 0, 0},
             "LINEAR");
  g.doc["animations"] = nlohmann::json::array({spin});
  std::string dir     = testFreshDir("gltf-animation-rigid");
  REQUIRE(g.writeGlb(dir + "/rigid.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/rigid.glb", &result));
  REQUIRE(result.animations.empty());
  REQUIRE(mentions(result.unsupported, "1 animation(s) ignored"));
  delete result.item;
  testRemoveDir(dir);
}
