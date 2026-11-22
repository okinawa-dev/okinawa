// tests/ok-gltf-export-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/exporters/gltf.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <unistd.h>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  // Base at the origin and Top one metre above it; a triangle on each,
  // each in its own colour.
  OkGltfExporter::Model twoBones() {
    OkGltfExporter::Model model;
    model.name = "Rig";
    model.skeleton.addBone("Base", -1, glm::vec3(0.0f), glm::quat(1, 0, 0, 0));
    model.skeleton.addBone("Top", 0, glm::vec3(0, 1, 0), glm::quat(1, 0, 0, 0));
    OkGltfExporter::Primitive low;
    low.positions                  = {0, 0, 0, 0.1f, 0, 0, 0, 0.1f, 0};
    low.normals                    = {0, 0, 1, 0, 0, 1, 0, 0, 1};
    low.indices                    = {0, 1, 2};
    low.joints                     = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    low.weights                    = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    low.baseColor                  = {0.8f, 0.2f, 0.2f, 1.0f};
    low.materialName               = "red";
    OkGltfExporter::Primitive high = low;
    high.positions                 = {0, 1, 0, 0.1f, 1, 0, 0, 1.1f, 0};
    high.joints                    = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    high.baseColor                 = {0.2f, 0.2f, 0.8f, 1.0f};
    high.materialName              = "blue";
    model.primitives.push_back(low);
    model.primitives.push_back(high);
    return model;
  }

  // The file and, once empty, its folder; whichever test runs last takes the
  // folder.
  void removeTemp(const std::string &path) {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(std::filesystem::path(path).parent_path(), ignored);
  }

  std::string tempFile(const std::string &name) {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                ("ok-gltf-export-" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    return (dir / name).string();
  }

  // The JSON chunk of .glb bytes.
  nlohmann::json glbJson(const std::vector<unsigned char> &bytes) {
    uint32_t length = 0;
    std::memcpy(&length, bytes.data() + 12, 4);
    std::string text(bytes.begin() + 20, bytes.begin() + 20 + length);
    return nlohmann::json::parse(text);
  }

  // An accessor's floats, read from the BIN chunk.
  std::vector<float> glbFloats(const std::vector<unsigned char> &bytes,
                               const nlohmann::json &doc, int accessor) {
    uint32_t jsonLength = 0;
    std::memcpy(&jsonLength, bytes.data() + 12, 4);
    size_t                bin = 20 + jsonLength + 8;
    const nlohmann::json &a   = doc["accessors"][static_cast<size_t>(accessor)];
    const nlohmann::json &v = doc["bufferViews"][a["bufferView"].get<size_t>()];
    size_t width = a["type"] == "VEC4" ? 4 : a["type"] == "VEC3" ? 3 : 1;
    std::vector<float> out(a["count"].get<size_t>() * width);
    std::memcpy(out.data(), bytes.data() + bin + v["byteOffset"].get<size_t>(),
                out.size() * sizeof(float));
    return out;
  }

}  // namespace

TEST_CASE("An exported skinned model imports with the same geometry, skin "
          "and colours",
          "[gltf-export]") {
  TestGLFWContext gl;
  std::string     path = tempFile("rig.glb");
  std::string     error;
  REQUIRE(OkGltfExporter::writeGlb(twoBones(), path, &error));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.skinned);
  OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result.item);
  REQUIRE(item != nullptr);
  const OkSkeleton &skeleton = item->getSkeleton();
  REQUIRE(skeleton.getBoneCount() == 2);
  REQUIRE(skeleton.getBone(0).name == "Base");
  REQUIRE(skeleton.getBone(1).name == "Top");
  REQUIRE(skeleton.getBone(1).parent == 0);
  REQUIRE_THAT(skeleton.getBone(1).translation.y, WithinAbs(1.0, 1e-6));
  REQUIRE_THAT(item->getInverseBindMatrices()[1][3].y, WithinAbs(-1.0, 1e-6));

  REQUIRE(item->getVertexCount() == 6);
  REQUIRE(item->getIndexCount() == 6);
  const float *v = item->getVertexData();
  // The second primitive's last vertex: (0, 1.1, 0), normal +z.
  REQUIRE_THAT(v[5 * OkItem::VERTEX_STRIDE + 1], WithinAbs(1.1, 1e-6));
  REQUIRE_THAT(v[5 * OkItem::VERTEX_STRIDE + 7], WithinAbs(1.0, 1e-6));
  REQUIRE(item->getJoints()[4 * 4] == 1.0f);  // vertex 4 on Top
  REQUIRE(item->getWeights()[4 * 4] == 1.0f);

  REQUIRE(item->getMaterialCount() == 2);
  const OkMaterial *red = item->getRangeMaterial(0);
  REQUIRE(red != nullptr);
  REQUIRE_THAT(red->tint[0], WithinAbs(0.8, 1.0 / 255.0));
  REQUIRE_THAT(red->tint[1], WithinAbs(0.2, 1.0 / 255.0));
  const OkMaterial *blue = item->getRangeMaterial(1);
  REQUIRE_THAT(blue->tint[2], WithinAbs(0.8, 1.0 / 255.0));

  // Turning Top moves the high triangle and not the low one.
  OkPose pose = skeleton.restPose();
  pose.rotations[1] =
      glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(item->setPose(pose));
  std::vector<float> xyz;
  item->skinPositions(&xyz);
  REQUIRE_THAT(xyz[1 * 3 + 0], WithinAbs(0.1, 1e-5));  // low: as it was
  REQUIRE_THAT(xyz[4 * 3 + 1],
               WithinAbs(1.1, 1e-5));  // high: (0.1,1) -> (0,1.1)
  delete item;
  removeTemp(path);
}

TEST_CASE("A model without a skin exports as a plain mesh", "[gltf-export]") {
  TestGLFWContext       gl;
  OkGltfExporter::Model model = twoBones();
  model.skeleton.clear();
  for (size_t i = 0; i < model.primitives.size(); i++) {
    model.primitives[i].joints.clear();
    model.primitives[i].weights.clear();
  }
  std::string path = tempFile("plain.glb");
  std::string error;
  REQUIRE(OkGltfExporter::writeGlb(model, path, &error));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE_FALSE(result.skinned);
  delete result.item;
  removeTemp(path);
}

TEST_CASE("What cannot be written is refused, naming it", "[gltf-export]") {
  OkGltfExporter::Model      model = twoBones();
  std::vector<unsigned char> bytes;
  std::string                error;
  model.primitives[1].indices = {0, 1, 7};
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 1: index 7 is past its 3 vertices");
  model                      = twoBones();
  model.primitives[0].joints = {0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0};
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: joint 5 is not a bone of the 2");
  model = twoBones();
  model.primitives[0].weights.pop_back();
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: joints and weights need four values a vertex");
  model = OkGltfExporter::Model();
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "the model has no primitives");
}

TEST_CASE("The written file is well formed", "[gltf-export]") {
  OkGltfExporter::Model model = twoBones();
  // Weights that do not add up to one are written normalised.
  model.primitives[0].weights = {2, 2, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  model.primitives[0].joints  = {0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  std::vector<unsigned char> bytes;
  std::string                error;
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  nlohmann::json doc = glbJson(bytes);
  for (size_t i = 0; i < doc["bufferViews"].size(); i++) {
    REQUIRE(doc["bufferViews"][i]["byteOffset"].get<size_t>() % 4 == 0);
  }
  const nlohmann::json &high = doc["meshes"][0]["primitives"][1];
  const nlohmann::json &position =
      doc["accessors"][high["attributes"]["POSITION"].get<size_t>()];
  REQUIRE(position["min"] == nlohmann::json::array({0.0f, 1.0f, 0.0f}));
  REQUIRE(position["max"] == nlohmann::json::array({0.1f, 1.1f, 0.0f}));
  REQUIRE(doc["skins"][0]["skeleton"] == 0);  // one root: Base
  const nlohmann::json &low = doc["meshes"][0]["primitives"][0];
  std::vector<float>    weights =
      glbFloats(bytes, doc, low["attributes"]["WEIGHTS_0"].get<int>());
  REQUIRE(weights.size() == 12);
  for (size_t v = 0; v < 3; v++) {
    REQUIRE_THAT(weights[v * 4] + weights[v * 4 + 1] + weights[v * 4 + 2] +
                     weights[v * 4 + 3],
                 WithinAbs(1.0, 1e-6));
  }
  REQUIRE_THAT(weights[0], WithinAbs(0.5, 1e-6));
  // Opaque colours say nothing of alpha; the material is a plain colour.
  REQUIRE_FALSE(doc["materials"][0].contains("alphaMode"));
  REQUIRE(doc["materials"][0]["pbrMetallicRoughness"]["metallicFactor"] == 0.0);
}

TEST_CASE("A skeleton with two roots names no skin root", "[gltf-export]") {
  TestGLFWContext       gl;
  OkGltfExporter::Model model = twoBones();
  model.skeleton.addBone("Loose", -1, glm::vec3(1, 0, 0),
                         glm::quat(1, 0, 0, 0));
  std::vector<unsigned char> bytes;
  std::string                error;
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  nlohmann::json doc = glbJson(bytes);
  REQUIRE_FALSE(doc["skins"][0].contains("skeleton"));
  REQUIRE(doc["skins"][0]["joints"].size() == 3);
  std::string path = tempFile("roots.glb");
  REQUIRE(OkGltfExporter::writeGlb(model, path, &error));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result.item);
  REQUIRE(item != nullptr);
  REQUIRE(item->getSkeleton().getBoneCount() == 3);
  delete item;
  removeTemp(path);
}

TEST_CASE("Exported materials import as a plain colour; see-through ones "
          "blend",
          "[gltf-export]") {
  TestGLFWContext       gl;
  OkGltfExporter::Model model      = twoBones();
  model.primitives[1].baseColor[3] = 0.5f;
  // A normal that is not unit length is written unit length.
  model.primitives[1].normals = {0, 0, 2, 0, 0, 2, 0, 0, 2};
  std::string path            = tempFile("blend.glb");
  std::string error;
  REQUIRE(OkGltfExporter::writeGlb(model, path, &error));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.unsupported.empty());
  REQUIRE(result.item->getRangeMaterial(0)->blend != OK_BLEND_ALPHA);
  REQUIRE(result.item->getRangeMaterial(1)->blend == OK_BLEND_ALPHA);
  REQUIRE_THAT(result.item->getRangeMaterial(1)->tint[3], WithinAbs(0.5, 1e-6));
  const float *v = result.item->getVertexData();
  REQUIRE_THAT(v[3 * OkItem::VERTEX_STRIDE + 7], WithinAbs(1.0, 1e-6));
  delete result.item;
  removeTemp(path);
}

TEST_CASE("Values that are not numbers, or weights that are none, are "
          "refused",
          "[gltf-export]") {
  std::vector<unsigned char> bytes;
  std::string                error;
  OkGltfExporter::Model      model = twoBones();
  model.primitives[0].weights[4]   = 0.0f;  // vertex 1 weighs nothing
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: vertex 1: weights sum to 0");
  model                          = twoBones();
  model.primitives[1].weights[9] = -0.5f;
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error ==
          "primitive 1: vertex 2: weights must be finite and not negative");
  model                            = twoBones();
  model.primitives[0].positions[4] = std::nanf("");
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: vertex 1: position is not finite");
  model                          = twoBones();
  model.primitives[0].normals[0] = 0.0f;
  model.primitives[0].normals[2] = 0.0f;
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: vertex 0: normal is not finite or has no "
                   "length");
  // A bone cannot be wrong: OkSkeleton::addBone refuses what is not
  // finite and keeps rotations unit length.
  model = twoBones();
  REQUIRE(model.skeleton.addBone("Bad", 1, glm::vec3(INFINITY, 0, 0),
                                 glm::quat(1, 0, 0, 0)) == -1);
  model                     = twoBones();
  model.inverseBind         = {glm::mat4(1.0f), glm::mat4(1.0f)};
  model.inverseBind[1][3].x = NAN;
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "inverse bind matrix 1 is not finite");
}

TEST_CASE("Sums past what a float holds, and bind matrices with no bones, "
          "are refused",
          "[gltf-export]") {
  std::vector<unsigned char> bytes;
  std::string                error;
  OkGltfExporter::Model      model = twoBones();
  // Each value is finite; the normal's length is not.
  model.primitives[0].normals[0] = 3e38f;
  model.primitives[0].normals[1] = 3e38f;
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 0: vertex 0: normal is not finite or has no "
                   "length");
  model                          = twoBones();
  model.primitives[1].weights[0] = 3e38f;
  model.primitives[1].weights[1] = 3e38f;
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "primitive 1: vertex 0: weights sum is not finite");
  model = OkGltfExporter::Model();
  OkGltfExporter::Primitive plain;
  plain.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  plain.indices   = {0, 1, 2};
  model.primitives.push_back(plain);
  model.inverseBind = {glm::mat4(1.0f)};
  REQUIRE_FALSE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(error == "inverseBind needs a skeleton");
}

TEST_CASE("The file names its generator", "[gltf-export]") {
  OkGltfExporter::Model      model = twoBones();
  std::vector<unsigned char> bytes;
  std::string                error;
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(glbJson(bytes)["asset"]["generator"] == "okinawa OkGltfExporter");
  model.generator = "creattor mesh_export";
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(glbJson(bytes)["asset"]["generator"] == "creattor mesh_export");
}

TEST_CASE("The file carries the caller's extras", "[gltf-export]") {
  OkGltfExporter::Model      model = twoBones();
  std::vector<unsigned char> bytes;
  std::string                error;
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE_FALSE(glbJson(bytes)["asset"].contains("extras"));
  model.extras["character"] = "hero";
  model.extras["mesh"]      = "hero-body";
  REQUIRE(OkGltfExporter::toGlb(model, &bytes, &error));
  REQUIRE(glbJson(bytes)["asset"]["extras"]["character"] == "hero");
  REQUIRE(glbJson(bytes)["asset"]["extras"]["mesh"] == "hero-body");
}
