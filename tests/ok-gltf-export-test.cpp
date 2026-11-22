// tests/ok-gltf-export-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/exporters/gltf.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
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
