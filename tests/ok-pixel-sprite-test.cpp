// tests/ok-pixel-sprite-test.cpp
#include "okinawa/config/config.hpp"
#include "okinawa/core/object.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "okinawa/render/palette.hpp"
#include "okinawa/render/pixel_pass.hpp"
#include "okinawa/render/render_target.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdlib>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

namespace {

  const int SIDE = 32;

  bool inPalette(const OkPalette &palette, const unsigned char *pixel) {
    for (int i = 0; i < palette.getSize(); i++) {
      const std::array<float, 3> &c    = palette.getColor(i);
      bool                        same = true;
      for (int k = 0; k < 3; k++) {
        int want =
            static_cast<int>(std::lround(c[static_cast<size_t>(k)] * 255.0f));
        if (std::abs(static_cast<int>(pixel[k]) - want) > 1) {
          same = false;
        }
      }
      if (same) {
        return true;
      }
    }
    return false;
  }

}  // namespace

TEST_CASE("A posed glTF model comes out as a sprite in palette colours",
          "[pixel-sprite]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  std::string dir = testFreshDir("pixel-sprite");
  // Mesh-space binds: the convention of the real Quaternius file.
  REQUIRE(testSkinnedScene(false, true).writeGlb(dir + "/body.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/body.glb", &result));
  OkSkinnedItem *body = dynamic_cast<OkSkinnedItem *>(result.item);
  REQUIRE(body != nullptr);
  REQUIRE(body->setPose(result.nodePose));
  body->updateTransform();

  OkPixelPass::Settings settings;
  settings.depthEdge = 0.05f;
  settings.palette.addColor(0.05f, 0.04f, 0.06f);
  settings.palette.addColor(0.5f, 0.5f, 0.5f);
  settings.palette.addColor(1.0f, 0.0f, 0.0f);
  settings.palette.addColor(0.9f, 0.9f, 0.9f);

  // Looking down -z at x -1..1, y 0..2.
  OkRenderTarget target;
  REQUIRE(target.resize(SIDE, SIDE));
  glm::mat4 view =
      glm::lookAt(glm::vec3(0, 0, 5), glm::vec3(0, 0, 0), glm::vec3(0, 1, 0));
  glm::mat4   proj = glm::ortho(-1.0f, 1.0f, 0.0f, 2.0f, 0.1f, 20.0f);
  OkPixelPass pass;
  std::vector<OkObject *> objects(1, body);
  REQUIRE(pass.render(target, glm::value_ptr(view), glm::value_ptr(proj),
                      objects.data(), objects.size(), settings));
  std::vector<unsigned char> rgba;
  REQUIRE(target.readPixels(rgba));

  int opaque = 0;
  for (size_t p = 0; p < rgba.size(); p += 4) {
    // Covered or not: an antialiased edge would leave alphas between.
    REQUIRE((rgba[p + 3] == 0 || rgba[p + 3] == 255));
    if (rgba[p + 3] == 255) {
      opaque++;
      REQUIRE(inPalette(settings.palette, &rgba[p]));
    }
  }
  REQUIRE(opaque > 0);
  // The body bent with the spine to about (-0.5, 1.0): column 8, row 15
  // from the top. Where it stood at rest, (0, 1.5), there is nothing.
  REQUIRE(rgba[(static_cast<size_t>(15) * SIDE + 8) * 4 + 3] == 255);
  REQUIRE(rgba[(static_cast<size_t>(7) * SIDE + 16) * 4 + 3] == 0);
  delete result.item;
  testRemoveDir(dir);
}
