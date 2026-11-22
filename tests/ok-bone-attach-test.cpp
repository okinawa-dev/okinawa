// tests/ok-bone-attach-test.cpp
#include "okinawa/core/camera.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>

using Catch::Matchers::WithinAbs;

namespace {

  const float CLOSE   = 1e-3f;
  const float HALF_PI = 1.57079632679f;

  OkItem *prop(const std::string &name) {
    std::array<float, 15> tri = {0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    std::array<unsigned int, 3> faces = {0, 1, 2};
    return new OkItem(name, tri.data(), static_cast<long>(tri.size()),
                      faces.data(), static_cast<long>(faces.size()));
  }

  glm::vec3 origin(const OkObject &object) {
    return glm::vec3(object.getTransformMatrix()[3]);
  }

  OkSkinnedItem *imported(const TestGltf &scene, const std::string &dir,
                          OkGltfImporter::Result *result) {
    REQUIRE(scene.writeGlb(dir + "/rig.glb"));
    REQUIRE(OkGltfImporter::importFile(dir + "/rig.glb", result));
    OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result->item);
    REQUIRE(item != nullptr);
    item->updateTransform();
    return item;
  }

}  // namespace

TEST_CASE("An object can be placed by a matrix instead of its TRS",
          "[bone-attach]") {
  TestGLFWContext context;
  OkItem         *parent = prop("parent");
  OkItem         *child  = prop("child");
  parent->setPosition(10.0f, 0.0f, 0.0f);
  parent->attach(child);
  child->setPosition(5.0f, 5.0f, 5.0f);
  child->setLocalMatrix(
      glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f)));
  REQUIRE(child->hasLocalMatrix());
  REQUIRE_THAT(origin(*child).x, WithinAbs(11.0f, CLOSE));
  REQUIRE_THAT(child->getPosition().y(), WithinAbs(2.0f, CLOSE));
  child->clearLocalMatrix();
  REQUIRE_THAT(origin(*child).x, WithinAbs(15.0f, CLOSE));
  delete child;
  delete parent;
}

TEST_CASE("A prop hung from a joint follows it as the item is posed",
          "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-pose");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig   = imported(testTPoseRig(), dir, &result);
  OkItem                *sword = prop("sword");
  REQUIRE(rig->attachToBone(sword, "handslot.r", false));
  REQUIRE(sword->getParent() == rig);
  REQUIRE_THAT(origin(*sword).y, WithinAbs(0.9f, CLOSE));

  OkPose pose = rig->getSkeleton().restPose();
  pose.rotations[static_cast<size_t>(rig->getSkeleton().findBone("hand.r"))] =
      glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(rig->setPose(pose));
  // The slot hangs 0.1 below the hand; turned a quarter about Z it ends
  // 0.1 along +x, and the prop's own x axis now points up.
  REQUIRE_THAT(origin(*sword).x, WithinAbs(0.6f, CLOSE));
  REQUIRE_THAT(origin(*sword).y, WithinAbs(1.0f, CLOSE));
  glm::vec3 axisX(sword->getTransformMatrix()[0]);
  REQUIRE_THAT(axisX.y, WithinAbs(1.0f, CLOSE));

  // Moving the whole item carries the prop with it.
  rig->setPosition(0.0f, 0.0f, 2.0f);
  REQUIRE_THAT(origin(*sword).z, WithinAbs(2.0f, CLOSE));
  delete sword;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A bone's scale is dropped unless asked for", "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-scale");
  OkGltfImporter::Result result;
  // The Quaternius-shaped rig: its bones carry the armature's scale 100.
  OkSkinnedItem *rig   = imported(testSkinnedScene(false, false), dir, &result);
  OkItem        *plain = prop("plain");
  OkItem        *stretchy = prop("stretchy");
  REQUIRE(rig->attachToBone(plain, "Spine", false));
  REQUIRE(rig->attachToBone(stretchy, "Spine", true));
  REQUIRE_THAT(origin(*plain).y, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(glm::length(glm::vec3(plain->getTransformMatrix()[0])),
               WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(glm::length(glm::vec3(stretchy->getTransformMatrix()[0])),
               WithinAbs(100.0f, 0.01f));
  delete plain;
  delete stretchy;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Hanging from a bone that is not there is refused", "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-missing");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig   = imported(testTPoseRig(), dir, &result);
  OkItem                *sword = prop("sword");
  REQUIRE_FALSE(rig->attachToBone(sword, "tail", false));
  REQUIRE(sword->getParent() == nullptr);
  REQUIRE_FALSE(rig->attachToBone(nullptr, "hand.r", false));
  delete sword;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A prop deleted or detached is forgotten", "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-forget");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig  = imported(testTPoseRig(), dir, &result);
  OkItem                *gone = prop("gone");
  OkItem                *kept = prop("kept");
  REQUIRE(rig->attachToBone(gone, "hand.r", false));
  REQUIRE(rig->attachToBone(kept, "hand.r", false));
  delete gone;
  rig->detachFromBone(kept);
  REQUIRE(kept->getParent() == nullptr);
  REQUIRE_FALSE(kept->hasLocalMatrix());
  // Posing touches neither.
  REQUIRE(rig->setPose(rig->getSkeleton().restPose()));
  REQUIRE(rig->getBoneAttachmentCount() == 0);
  delete kept;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Children of a prop on a bone sit where they are drawn",
          "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-grandchild");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig   = imported(testTPoseRig(), dir, &result);
  OkItem                *sword = prop("sword");
  OkItem                *gem   = prop("gem");
  REQUIRE(rig->attachToBone(sword, "handslot.r", false));
  sword->attach(gem);
  gem->setPosition(0.0f, 0.0f, 1.0f);

  OkPose pose = rig->getSkeleton().restPose();
  pose.rotations[static_cast<size_t>(rig->getSkeleton().findBone("hand.r"))] =
      glm::angleAxis(HALF_PI, glm::vec3(0.0f, 1.0f, 0.0f));
  REQUIRE(rig->setPose(pose));
  // A quarter turn about Y takes the sword's z axis to +x.
  OkPoint at = gem->getPosition();
  REQUIRE_THAT(at.x(), WithinAbs(origin(*gem).x, CLOSE));
  REQUIRE_THAT(at.x(), WithinAbs(1.5f, CLOSE));
  REQUIRE_THAT(at.y(), WithinAbs(0.9f, CLOSE));
  REQUIRE_THAT(at.z(), WithinAbs(0.0f, CLOSE));
  delete gem;
  delete sword;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A camera hung from a bone looks along the bone", "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-camera");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig    = imported(testTPoseRig(), dir, &result);
  OkCamera              *camera = new OkCamera("eye", 64, 64);
  camera->setPerspective(45.0f, 0.1f, 100.0f);
  REQUIRE(rig->attachToBone(camera, "handslot.r", false));

  OkPose pose = rig->getSkeleton().restPose();
  pose.rotations[static_cast<size_t>(rig->getSkeleton().findBone("hand.r"))] =
      glm::angleAxis(HALF_PI, glm::vec3(0.0f, 1.0f, 0.0f));
  REQUIRE(rig->setPose(pose));
  // Forward is -z; a quarter turn about Y takes it to -x.
  OkPoint forward = camera->getRotation().getForwardVector();
  REQUIRE_THAT(forward.x(), WithinAbs(-1.0f, CLOSE));
  REQUIRE_THAT(forward.y(), WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(forward.z(), WithinAbs(0.0f, CLOSE));
  // The eye sits at the slot, and a point ahead of it is straight ahead.
  glm::vec4 eye = camera->getView() * glm::vec4(0.5f, 0.9f, 0.0f, 1.0f);
  REQUIRE_THAT(glm::length(glm::vec3(eye)), WithinAbs(0.0f, CLOSE));
  glm::vec4 ahead = camera->getView() * glm::vec4(-0.5f, 0.9f, 0.0f, 1.0f);
  REQUIRE_THAT(ahead.x, WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(ahead.y, WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(ahead.z, WithinAbs(-1.0f, CLOSE));
  delete camera;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Placing a camera by a matrix updates its view at once",
          "[bone-attach]") {
  OkCamera *camera = new OkCamera("eye", 64, 64);
  camera->setPerspective(45.0f, 0.1f, 100.0f);
  camera->updateTransform();
  camera->setLocalMatrix(
      glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f)));
  glm::vec4 eye = camera->getView() * glm::vec4(1.0f, 2.0f, 3.0f, 1.0f);
  REQUIRE_THAT(glm::length(glm::vec3(eye)), WithinAbs(0.0f, CLOSE));
  camera->clearLocalMatrix();
  glm::vec4 origin0 = camera->getView() * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
  REQUIRE_THAT(glm::length(glm::vec3(origin0)), WithinAbs(0.0f, CLOSE));
  delete camera;
}

TEST_CASE("Deleting the rig leaves a prop on its bone standing on its own",
          "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-rig-gone");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig   = imported(testTPoseRig(), dir, &result);
  OkItem                *sword = prop("sword");
  sword->setPosition(0.0f, 0.0f, 4.0f);
  REQUIRE(rig->attachToBone(sword, "handslot.r", false));
  delete result.item;
  REQUIRE(sword->getParent() == nullptr);
  REQUIRE_FALSE(sword->hasLocalMatrix());
  REQUIRE_THAT(origin(*sword).z, WithinAbs(4.0f, CLOSE));
  delete sword;
  testRemoveDir(dir);
}

TEST_CASE("A stale prop is not counted, and detaching another prunes it",
          "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-stale");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig  = imported(testTPoseRig(), dir, &result);
  OkItem                *gone = prop("gone");
  OkItem                *kept = prop("kept");
  REQUIRE(rig->attachToBone(gone, "hand.r", false));
  REQUIRE(rig->attachToBone(kept, "hand.r", false));
  delete gone;
  REQUIRE(rig->getBoneAttachmentCount() == 1);
  rig->detachFromBone(kept);
  REQUIRE(rig->getBoneAttachmentCount() == 0);
  delete kept;
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("An object placed by a rolled matrix reports its roll",
          "[bone-attach]") {
  OkItem    *parent = prop("parent");
  OkItem    *child  = prop("child");
  OkRotation rolled(0.3f, 0.5f, 0.7f);
  parent->attach(child);
  child->setLocalMatrix(rolled.getMatrix());
  OkRotation reported = child->getRotation();
  REQUIRE_THAT(reported.getPitch(), WithinAbs(0.3f, CLOSE));
  REQUIRE_THAT(reported.getYaw(), WithinAbs(0.5f, CLOSE));
  REQUIRE_THAT(reported.getRoll(), WithinAbs(0.7f, CLOSE));
  delete child;
  delete parent;
}

TEST_CASE("A prop on a rolled bone reports the roll it is drawn with",
          "[bone-attach]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("bone-attach-roll");
  OkGltfImporter::Result result;
  OkSkinnedItem         *rig   = imported(testTPoseRig(), dir, &result);
  OkItem                *sword = prop("sword");
  REQUIRE(rig->attachToBone(sword, "handslot.r", false));
  OkPose pose = rig->getSkeleton().restPose();
  pose.rotations[static_cast<size_t>(rig->getSkeleton().findBone("hand.r"))] =
      glm::angleAxis(0.6f, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(rig->setPose(pose));
  // Turned about Z alone: no pitch, no yaw, a roll of the angle.
  OkRotation reported = sword->getRotation();
  REQUIRE_THAT(reported.getPitch(), WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(reported.getYaw(), WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(reported.getRoll(), WithinAbs(0.6f, CLOSE));
  delete sword;
  delete result.item;
  testRemoveDir(dir);
}
