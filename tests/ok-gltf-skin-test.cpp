// tests/ok-gltf-skin-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  const float CLOSE = 1e-3f;

  glm::vec3 boneAt(const OkSkinnedItem &item, const OkPose &pose,
                   const std::string &bone) {
    std::vector<glm::mat4> world;
    item.getSkeleton().worldTransforms(pose, &world);
    return glm::vec3(
        world[static_cast<size_t>(item.getSkeleton().findBone(bone))][3]);
  }

  glm::vec3 vertexAt(const std::vector<float> &xyz, size_t v) {
    return glm::vec3(xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]);
  }

  void requireNear(const glm::vec3 &got, float x, float y, float z) {
    REQUIRE_THAT(got.x, WithinAbs(x, CLOSE));
    REQUIRE_THAT(got.y, WithinAbs(y, CLOSE));
    REQUIRE_THAT(got.z, WithinAbs(z, CLOSE));
  }

  bool mentions(const std::vector<std::string> &lines,
                const std::string              &part) {
    for (size_t i = 0; i < lines.size(); i++) {
      if (lines[i].find(part) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  /** @brief Write a scene as .glb and import it. */
  OkSkinnedItem *importScene(const TestGltf &scene, const std::string &dir,
                             OkGltfImporter::Result *result) {
    std::string path = dir + "/rig.glb";
    REQUIRE(scene.writeGlb(path));
    REQUIRE(OkGltfImporter::importFile(path, result));
    REQUIRE(result->skinned);
    OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result->item);
    REQUIRE(item != nullptr);
    return item;
  }

  /**
   * @brief Joints "Base" at the origin and "Top" at (0, 1, 0), bound
   *        where they stand (or, without `withBinds`, with no inverse
   *        bind matrices at all), and a "Top_end" tip above Top.
   */
  TestGltf twoJoints(bool withBinds) {
    TestGltf       g;
    nlohmann::json base;
    base["name"] = "Base";
    g.addNode(base, -1);
    nlohmann::json top;
    top["name"]        = "Top";
    top["translation"] = testVec3(0, 1, 0);
    g.addNode(top, 0);
    nlohmann::json tip;
    tip["name"]        = "Top_end";
    tip["translation"] = testVec3(0, 0.5f, 0);
    g.addNode(tip, 1);
    nlohmann::json skin;
    skin["joints"] = nlohmann::json::array({0, 1});
    if (withBinds) {
      std::vector<glm::mat4> binds;
      binds.push_back(glm::mat4(1.0f));
      binds.push_back(
          glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.0f, 0.0f)));
      skin["inverseBindMatrices"] = g.addMatrices(binds);
    }
    g.addSkin(skin);
    return g;
  }

  /** @brief A Body node wearing skin 0, one triangle with `attributes`. */
  void addBody(TestGltf *g, nlohmann::json attributes) {
    std::vector<float> pos = {0, 0, 0, 0.1f, 0, 0, 0, 0.1f, 0};
    attributes["POSITION"] = g->addFloats(pos, "VEC3", 3);
    nlohmann::json prim;
    prim["attributes"] = attributes;
    nlohmann::json mesh;
    mesh["primitives"] = nlohmann::json::array({prim});
    int            m   = g->addMesh(mesh);
    nlohmann::json body;
    body["name"] = "Body";
    body["mesh"] = m;
    body["skin"] = 0;
    g->addNode(body, -1);
  }

}  // namespace

TEST_CASE("Joints and tip nodes become one skeleton, parents first",
          "[gltf-skin]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-bones");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item =
      importScene(testSkinnedScene(false, false), dir, &result);
  const OkSkeleton &skeleton = item->getSkeleton();
  // Two skins over the same joints: one skeleton. The tip node is a bone;
  // the sword, which has a mesh, is not.
  REQUIRE(skeleton.getBoneCount() == 4);
  REQUIRE(skeleton.getBone(0).name == "Root");
  REQUIRE(skeleton.getBone(1).name == "Spine");
  REQUIRE(skeleton.getBone(2).name == "Spine_end");
  REQUIRE(skeleton.getBone(3).name == "Foot");
  REQUIRE(skeleton.getBone(0).parent == -1);
  REQUIRE(skeleton.getBone(2).parent == 1);
  // The foot hangs from the root, as in the file.
  REQUIRE(skeleton.getBone(3).parent == 0);
  REQUIRE(result.primitiveCount == 3);
  REQUIRE_FALSE(mentions(result.unsupported, "skin"));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("The rest pose is the bind pose, in scene space (Y up, metres)",
          "[gltf-skin]") {
  // Scene-relative and mesh-space inverse binds give the same numbers.
  bool                   meshSpace = GENERATE(false, true);
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-bind");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item =
      importScene(testSkinnedScene(false, meshSpace), dir, &result);
  OkPose rest = item->getSkeleton().restPose();
  // The armature's turn and scale are inside the bones, not left out.
  requireNear(boneAt(*item, rest, "Root"), 0, 0, 0);
  requireNear(boneAt(*item, rest, "Spine"), 0, 1, 0);
  requireNear(boneAt(*item, rest, "Spine_end"), 0, 1.5f, 0);
  requireNear(boneAt(*item, rest, "Foot"), 0.2f, 0, 0);
  // At rest the mesh is drawn as it was modelled.
  for (size_t b = 0; b < item->getSkinMatrices().size(); b++) {
    requireNear(glm::vec3(item->getSkinMatrices()[b][3]), 0, 0, 0);
    REQUIRE_THAT(item->getSkinMatrices()[b][1][1], WithinAbs(1.0f, CLOSE));
  }
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Vertices: skinned ones as written, rigid ones at their bone",
          "[gltf-skin]") {
  // Scene-relative and mesh-space inverse binds give the same numbers.
  bool                   meshSpace = GENERATE(false, true);
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-vertices");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item =
      importScene(testSkinnedScene(false, meshSpace), dir, &result);
  // Scene order: the sword (3 vertices), the body (4), the legs (3).
  REQUIRE(item->getVertexCount() == 10);
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  // The sword hangs 0.003 armature units (0.3 m) above the spine's bind.
  requireNear(vertexAt(xyz, 0), 0, 1.3f, 0);
  requireNear(vertexAt(xyz, 1), 0.1f, 1.3f, 0);
  // The body comes out in the scene whichever space its skin was
  // written in; its node transform (-90 deg, x100) is not applied twice.
  requireNear(vertexAt(xyz, 3), -0.1f, 1.4f, 0);
  // Every influence is numbered as a bone of the item, whichever skin
  // the mesh named it in.
  REQUIRE(item->getJoints()[0] == 1.0f);  // sword on Spine
  REQUIRE(item->getWeights()[0] == 1.0f);
  REQUIRE(item->getJoints()[12] == 1.0f);  // body on Spine
  REQUIRE(item->getJoints()[28] == 1.0f);  // legs: skin 1's 0 is Spine
  REQUIRE(item->getJoints()[32] == 0.0f);  // legs: skin 1's 1 is Root
  REQUIRE(item->getWeights()[32] == 1.0f);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("The file's node pose comes back as a pose of the skeleton",
          "[gltf-skin]") {
  // Scene-relative and mesh-space inverse binds give the same numbers.
  bool                   meshSpace = GENERATE(false, true);
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-pose");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item =
      importScene(testSkinnedScene(false, meshSpace), dir, &result);
  REQUIRE(result.nodePose.rotations.size() == 4);
  REQUIRE(item->setPose(result.nodePose));
  // The spine is bent a quarter turn about Z in the file's own pose.
  requireNear(boneAt(*item, result.nodePose, "Spine_end"), -0.5f, 1, 0);
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  requireNear(vertexAt(xyz, 0), -0.3f, 1, 0);     // the sword follows
  requireNear(vertexAt(xyz, 3), -0.4f, 0.9f, 0);  // the body follows
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A skin that disagrees about the bind pose is listed and skipped",
          "[gltf-skin]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-disagree");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item =
      importScene(testSkinnedScene(true, false), dir, &result);
  REQUIRE(mentions(result.unsupported, "disagrees"));
  REQUIRE(result.primitiveCount == 2);
  REQUIRE(item->getVertexCount() == 7);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A T-pose rig with identity nodes: bind and node pose agree",
          "[gltf-skin]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-skin-tpose");
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(testTPoseRig(), dir, &result);
  REQUIRE(item->getSkeleton().getBoneCount() == 3);
  REQUIRE(item->getSkeleton().findBone("handslot.r") == 2);
  REQUIRE(item->setPose(result.nodePose));
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  requireNear(vertexAt(xyz, 1), 0.6f, 1.0f, 0);
  requireNear(boneAt(*item, result.nodePose, "handslot.r"), 0.5f, 0.9f, 0);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A skeleton that cannot be built is an error that says why",
          "[gltf-skin]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-skin-too-many");
  // A chain of one joint more than the engine draws.
  int            count = OkSkinnedItem::MAX_BONES + 1;
  TestGltf       g;
  nlohmann::json joints = nlohmann::json::array();
  int            parent = -1;
  for (int j = 0; j < count; j++) {
    nlohmann::json joint;
    joint["name"]        = "j" + std::to_string(j);
    joint["translation"] = testVec3(0, 0.01f, 0);
    parent               = g.addNode(joint, parent);
    joints.push_back(parent);
  }
  nlohmann::json skin;
  skin["joints"] = joints;
  g.addSkin(skin);
  std::vector<float>          pos     = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  std::vector<unsigned short> weights = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  std::vector<float>          amount  = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json              prim;
  prim["attributes"]["POSITION"]  = g.addFloats(pos, "VEC3", 3);
  prim["attributes"]["JOINTS_0"]  = g.addJoints(weights);
  prim["attributes"]["WEIGHTS_0"] = g.addFloats(amount, "VEC4", 4);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({prim});
  g.addMesh(mesh);
  nlohmann::json body;
  body["mesh"] = 0;
  body["skin"] = 0;
  g.addNode(body, -1);
  std::string path = dir + "/chain.glb";
  REQUIRE(g.writeGlb(path));

  OkGltfImporter::Result result;
  REQUIRE_FALSE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.item == nullptr);
  REQUIRE(result.error.find(path) != std::string::npos);
  REQUIRE(result.error.find("bones") != std::string::npos);
  testRemoveDir(dir);
}

TEST_CASE("More than four influences: the four heaviest, renormalised",
          "[gltf-skin]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-skin-eight");
  TestGltf        g   = twoJoints(true);
  // Per vertex, set 0 and set 1: the heaviest four are 0.4 on Top, 0.2
  // on Base, 0.15 on Top and 0.1 on Top; they add up to 0.85.
  std::vector<unsigned short> joints0 = {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1};
  std::vector<float> weights0 = {0.05f, 0.15f, 0.02f, 0.03f, 0.05f, 0.15f,
                                 0.02f, 0.03f, 0.05f, 0.15f, 0.02f, 0.03f};
  std::vector<unsigned short> joints1 = {1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0};
  std::vector<float> weights1         = {0.4f, 0.2f,  0.1f, 0.05f, 0.4f, 0.2f,
                                         0.1f, 0.05f, 0.4f, 0.2f,  0.1f, 0.05f};
  nlohmann::json     attributes;
  attributes["JOINTS_0"]  = g.addJoints(joints0);
  attributes["WEIGHTS_0"] = g.addFloats(weights0, "VEC4", 4);
  attributes["JOINTS_1"]  = g.addJoints(joints1);
  attributes["WEIGHTS_1"] = g.addFloats(weights1, "VEC4", 4);
  addBody(&g, attributes);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  REQUIRE(mentions(result.unsupported, "the four heaviest"));
  REQUIRE(mentions(result.unsupported, "primitive 0: more than four"));
  const std::vector<float> &j = item->getJoints();
  const std::vector<float> &w = item->getWeights();
  REQUIRE(j[0] == 1.0f);
  REQUIRE(j[1] == 0.0f);
  REQUIRE(j[2] == 1.0f);
  REQUIRE(j[3] == 1.0f);
  REQUIRE_THAT(w[0], WithinAbs(0.4f / 0.85f, CLOSE));
  REQUIRE_THAT(w[1], WithinAbs(0.2f / 0.85f, CLOSE));
  REQUIRE_THAT(w[2], WithinAbs(0.15f / 0.85f, CLOSE));
  REQUIRE_THAT(w[3], WithinAbs(0.1f / 0.85f, CLOSE));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A joint index past the skin's joints is dropped and listed",
          "[gltf-skin]") {
  TestGLFWContext             context;
  std::string                 dir    = testFreshDir("gltf-skin-past");
  TestGltf                    g      = twoJoints(true);
  std::vector<unsigned short> joints = {0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  std::vector<float> weights = {0.5f, 0.5f, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json     attributes;
  attributes["JOINTS_0"]  = g.addJoints(joints);
  attributes["WEIGHTS_0"] = g.addFloats(weights, "VEC4", 4);
  addBody(&g, attributes);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  REQUIRE(mentions(result.unsupported,
                   "joint index past the skin's joints, dropped"));
  // What is left is renormalised onto the joint that is there.
  REQUIRE(item->getJoints()[0] == 0.0f);
  REQUIRE_THAT(item->getWeights()[0], WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(item->getWeights()[1], WithinAbs(0.0f, CLOSE));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Normalised byte and short weights and byte joints are read",
          "[gltf-skin]") {
  bool                       shortWeights = GENERATE(false, true);
  TestGLFWContext            context;
  std::string                dir    = testFreshDir("gltf-skin-normalised");
  TestGltf                   g      = twoJoints(true);
  std::vector<unsigned char> joints = {1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0};
  nlohmann::json             attributes;
  attributes["JOINTS_0"] =
      g.addAccessor(joints.data(), joints.size(), 5121, 3, "VEC4", false);
  if (shortWeights) {
    std::vector<unsigned short> weights = {65535, 0, 0,     0,     65535, 0,
                                           0,     0, 32768, 32767, 0,     0};
    attributes["WEIGHTS_0"] = g.addAccessor(weights.data(), weights.size() * 2,
                                            5123, 3, "VEC4", true);
  } else {
    std::vector<unsigned char> weights = {255, 0, 0,   0,   255, 0,
                                          0,   0, 128, 127, 0,   0};
    attributes["WEIGHTS_0"] =
        g.addAccessor(weights.data(), weights.size(), 5121, 3, "VEC4", true);
  }
  addBody(&g, attributes);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  REQUIRE(item->getJoints()[0] == 1.0f);
  REQUIRE_THAT(item->getWeights()[0], WithinAbs(1.0f, CLOSE));
  REQUIRE(item->getJoints()[8] == 0.0f);
  REQUIRE(item->getJoints()[9] == 1.0f);
  REQUIRE_THAT(item->getWeights()[8] + item->getWeights()[9],
               WithinAbs(1.0f, CLOSE));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A skin without inverse bind matrices binds every joint at the "
          "identity",
          "[gltf-skin]") {
  TestGLFWContext             context;
  std::string                 dir     = testFreshDir("gltf-skin-no-binds");
  TestGltf                    g       = twoJoints(false);
  std::vector<unsigned short> joints  = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  std::vector<float>          weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json              attributes;
  attributes["JOINTS_0"]  = g.addJoints(joints);
  attributes["WEIGHTS_0"] = g.addFloats(weights, "VEC4", 4);
  addBody(&g, attributes);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  REQUIRE(item->getSkeleton().getBoneCount() == 3);
  // glTF's default: every joint bound at the identity, so at rest the
  // joints all stand at the origin and the mesh is drawn as written.
  OkPose rest = item->getSkeleton().restPose();
  requireNear(boneAt(*item, rest, "Top"), 0, 0, 0);
  for (size_t b = 0; b < item->getSkinMatrices().size(); b++) {
    requireNear(glm::vec3(item->getSkinMatrices()[b][3]), 0, 0, 0);
  }
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  requireNear(vertexAt(xyz, 1), 0.1f, 0, 0);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A childless camera or light under a joint is not a bone",
          "[gltf-skin]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-skin-camera-tip");
  TestGltf        g   = twoJoints(true);
  nlohmann::json  camera;
  camera["type"]                 = "perspective";
  camera["perspective"]["yfov"]  = 0.8f;
  camera["perspective"]["znear"] = 0.1f;
  g.doc["cameras"]               = nlohmann::json::array({camera});
  nlohmann::json eye;
  eye["name"]   = "Eye";
  eye["camera"] = 0;
  g.addNode(eye, 1);
  nlohmann::json light;
  light["type"]           = "point";
  g.doc["extensionsUsed"] = nlohmann::json::array({"KHR_lights_punctual"});
  g.doc["extensions"]["KHR_lights_punctual"]["lights"] =
      nlohmann::json::array({light});
  nlohmann::json lamp;
  lamp["name"]                                       = "Lamp";
  lamp["extensions"]["KHR_lights_punctual"]["light"] = 0;
  g.addNode(lamp, 1);
  std::vector<unsigned short> joints  = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  std::vector<float>          weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json              attributes;
  attributes["JOINTS_0"]  = g.addJoints(joints);
  attributes["WEIGHTS_0"] = g.addFloats(weights, "VEC4", 4);
  addBody(&g, attributes);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  // Base, Top and the Top_end tip; neither the eye nor the lamp.
  REQUIRE(item->getSkeleton().getBoneCount() == 3);
  REQUIRE(item->getSkeleton().findBone("Eye") < 0);
  REQUIRE(item->getSkeleton().findBone("Lamp") < 0);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A rigid mesh under a plain node under a joint rides that joint",
          "[gltf-skin]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-skin-rigid-deep");
  TestGltf        g   = testTPoseRig();
  nlohmann::json  grip;
  grip["name"]                = "Grip";
  grip["translation"]         = testVec3(0, 0.1f, 0);
  int                gripNode = g.addNode(grip, 2);  // under hand.r
  std::vector<float> pos      = {0, 0, 0, 0.1f, 0, 0, 0, 0.1f, 0};
  nlohmann::json     prim;
  prim["attributes"]["POSITION"] = g.addFloats(pos, "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({prim});
  nlohmann::json blade;
  blade["name"]        = "Blade";
  blade["mesh"]        = g.addMesh(mesh);
  blade["translation"] = testVec3(0, 0.1f, 0);
  g.addNode(blade, gripNode);
  OkGltfImporter::Result result;
  OkSkinnedItem         *item = importScene(g, dir, &result);
  REQUIRE(item->getSkeleton().getBoneCount() == 3);
  REQUIRE(item->getSkeleton().findBone("Grip") < 0);
  // Scene order: the blade comes before the body.
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  requireNear(vertexAt(xyz, 0), 0.5f, 1.2f, 0);
  REQUIRE(item->getJoints()[0] == 1.0f);  // hand.r
  REQUIRE(item->getWeights()[0] == 1.0f);
  REQUIRE(item->setPose(result.nodePose));
  delete result.item;
  testRemoveDir(dir);
}
