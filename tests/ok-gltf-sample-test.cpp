// tests/ok-gltf-sample-test.cpp
#include "okinawa/core/object.hpp"
#include "okinawa/handlers/textures.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "okinawa/render/pixel_pass.hpp"
#include "okinawa/render/preview.hpp"
#include "okinawa/render/render_target.hpp"
#include "test-opengl.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cstdlib>
#include <filesystem>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

// Run with, for instance:
//   OKINAWA_GLTF_QUATERNIUS=/path/hooded-adventurer.glb \
//   OKINAWA_GLTF_KAYKIT=/path/Rogue_Hooded.glb \
//   OKINAWA_GLTF_KAYKIT_RIG=/path/Rig_Medium_General.glb \
//   OKINAWA_GLTF_KAYKIT_PROP=/path/sword_1handed.gltf \
//   xmake run okinawa_test "[.gltf-sample]"
//
// The cases are hidden and each one SKIPs when its variable is unset.
// With none of them set every case is skipped, and Catch2 then exits
// with code 4 ("all tests were skipped"): that is not a failure of the
// importer, it is the files not having been given.

namespace {

  std::string fileFrom(const char *variable) {
    const char *value = std::getenv(variable);
    return value == nullptr ? std::string() : std::string(value);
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

  /** @brief Lowest and highest y of the posed mesh. */
  void heightOf(const OkSkinnedItem &item, float *low, float *high) {
    std::vector<float> xyz;
    item.skinPositions(&xyz);
    *low  = 1.0e9f;
    *high = -1.0e9f;
    for (size_t v = 0; v + 2 < xyz.size(); v += 3) {
      *low  = std::min(*low, xyz[v + 1]);
      *high = std::max(*high, xyz[v + 1]);
    }
  }

  /** @brief Opaque pixels of the item drawn as a 96 x 80 sprite. */
  int spritePixels(OkSkinnedItem *item, float height) {
    OkRenderTarget target;
    target.resize(96, 80);
    std::array<float, 3>  centre = {0.0f, height * 0.5f, 0.0f};
    std::array<float, 16> view;
    OkPreview::orbit(centre.data(), 0.0f, 35.0f, 10.0f, 1.2f, 30.0f, 0.1f,
                     50.0f, view.data(), nullptr);
    float     half = height * 0.6f;
    glm::mat4 proj =
        glm::ortho(-half * 1.2f, half * 1.2f, -half, half, 0.1f, 50.0f);
    OkPixelPass           pass;
    OkPixelPass::Settings settings;
    settings.depthEdge = height * 0.05f;
    std::vector<OkObject *> objects(1, item);
    item->updateTransform();
    pass.render(target, view.data(), glm::value_ptr(proj), objects.data(),
                objects.size(), settings);
    std::vector<unsigned char> rgba;
    target.readPixels(rgba);
    int opaque = 0;
    for (size_t p = 3; p < rgba.size(); p += 4) {
      if (rgba[p] == 255) {
        opaque++;
      }
    }
    return opaque;
  }

}  // namespace

TEST_CASE("Quaternius Hooded Adventurer", "[.gltf-sample]") {
  std::string path = fileFrom("OKINAWA_GLTF_QUATERNIUS");
  if (path.empty()) {
    SKIP("set OKINAWA_GLTF_QUATERNIUS to hooded-adventurer.glb");
  }
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.skinned);
  OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result.item);
  // 62 joints over four skins, merged, and 17 tip nodes (the sword,
  // which has a mesh, is not one).
  REQUIRE(item->getSkeleton().getBoneCount() == 79);
  REQUIRE(result.primitiveCount == 17);
  REQUIRE(mentions(result.unsupported, "24 animation(s) ignored"));
  REQUIRE(mentions(result.unsupported, "metallic and roughness"));
  REQUIRE_FALSE(mentions(result.unsupported, "disagrees"));
  // Y up, metres, standing on the ground: measured on the file with the
  // mesh-space binds taken to the scene, 0 to 1.877 in the bind (T) pose
  // and -0.002 to 1.835 in the file's idle pose. Left in mesh space the
  // body would be Z up and a hundredth of that.
  float low  = 0.0f;
  float high = 0.0f;
  heightOf(*item, &low, &high);
  REQUIRE_THAT(low, Catch::Matchers::WithinAbs(0.0f, 0.01f));
  REQUIRE_THAT(high, Catch::Matchers::WithinAbs(1.877f, 0.01f));
  REQUIRE(item->setPose(result.nodePose));
  heightOf(*item, &low, &high);
  REQUIRE_THAT(low, Catch::Matchers::WithinAbs(-0.002f, 0.01f));
  REQUIRE_THAT(high, Catch::Matchers::WithinAbs(1.835f, 0.01f));
  REQUIRE(spritePixels(item, high) > 100);
  delete result.item;
}

TEST_CASE("KayKit Rogue Hooded, its rig file and a prop", "[.gltf-sample]") {
  std::string path = fileFrom("OKINAWA_GLTF_KAYKIT");
  if (path.empty()) {
    SKIP("set OKINAWA_GLTF_KAYKIT to Rogue_Hooded.glb");
  }
  TestGLFWContext        context;
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.skinned);
  OkSkinnedItem *item = dynamic_cast<OkSkinnedItem *>(result.item);
  REQUIRE(item->getSkeleton().getBoneCount() == 23);
  REQUIRE(result.primitiveCount == 8);
  REQUIRE(item->getSkeleton().findBone("handslot.r") >= 0);
  // The palette atlas is embedded and loaded, under the file's canonical
  // path, the image's place and a stamp of what it held.
  std::string prefix =
      std::filesystem::weakly_canonical(std::filesystem::path(path)).string() +
      "#image0@";
  std::vector<std::string> names =
      OkTextureHandler::getInstance()->getTextureNames();
  bool loaded = false;
  for (size_t i = 0; i < names.size(); i++) {
    if (names[i].compare(0, prefix.size(), prefix) == 0) {
      loaded = true;
    }
  }
  REQUIRE(loaded);
  // A true T-pose: bind and node pose agree, about 2.17 units tall.
  float low  = 0.0f;
  float high = 0.0f;
  REQUIRE(item->setPose(result.nodePose));
  heightOf(*item, &low, &high);
  REQUIRE(high - low > 1.8f);
  REQUIRE(high - low < 2.5f);
  REQUIRE(spritePixels(item, high) > 100);

  std::string prop = fileFrom("OKINAWA_GLTF_KAYKIT_PROP");
  if (!prop.empty()) {
    OkGltfImporter::Result weapon;
    REQUIRE(OkGltfImporter::importFile(prop, &weapon));
    REQUIRE_FALSE(weapon.skinned);
    REQUIRE(item->attachToBone(weapon.item, "handslot.r", false));
    delete weapon.item;
  }
  std::string rig = fileFrom("OKINAWA_GLTF_KAYKIT_RIG");
  if (!rig.empty()) {
    OkGltfImporter::Result animations;
    REQUIRE(OkGltfImporter::importFile(rig, &animations));
    REQUIRE(mentions(animations.unsupported, "animation(s) ignored"));
    delete animations.item;
  }
  delete result.item;
}
