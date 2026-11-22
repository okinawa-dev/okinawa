// tests/ok-pixel-pass-test.cpp
#include "okinawa/config/config.hpp"
#include "okinawa/core/object.hpp"
#include "okinawa/handlers/textures.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/render/palette.hpp"
#include "okinawa/render/pixel_pass.hpp"
#include "okinawa/render/render_target.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

// The pixel pass read back pixel by pixel. An 8 x 8 target looks at
// -1..1 with an orthographic camera down -z; quads face +z.

namespace {

  const int SIDE = 8;

  OkItem *quad(const std::string &name, float half, float z, float r, float g,
               float b) {
    std::array<float, 20> v = {
        -half, -half, z, 0.0f, 0.0f,  //
        half,  -half, z, 1.0f, 0.0f,  //
        half,  half,  z, 1.0f, 1.0f,  //
        -half, half,  z, 0.0f, 1.0f,  //
    };
    std::array<unsigned int, 6> faces = {0, 1, 2, 0, 2, 3};
    OkItem *item = new OkItem(name, v.data(), static_cast<long>(v.size()),
                              faces.data(), static_cast<long>(faces.size()));
    item->setFillColor(r, g, b);
    item->updateTransform();
    return item;
  }

  /** @brief Draw objects through the pass and read the target back. */
  std::vector<unsigned char> draw(OkPixelPass                   &pass,
                                  const OkPixelPass::Settings   &settings,
                                  const std::vector<OkObject *> &objects) {
    OkRenderTarget target;
    target.resize(SIDE, SIDE);
    glm::mat4 view = glm::mat4(1.0f);
    glm::mat4 proj = glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 10.0f);
    OkConfig::setBool("graphics.textures", true);
    REQUIRE(pass.render(target, glm::value_ptr(view), glm::value_ptr(proj),
                        objects.data(), objects.size(), settings));
    std::vector<unsigned char> rgba;
    REQUIRE(target.readPixels(rgba));
    return rgba;
  }

  /** @brief A pixel, x from the left and y from the top. */
  std::array<int, 4> at(const std::vector<unsigned char> &rgba, int x, int y) {
    size_t             i   = (static_cast<size_t>(y) * SIDE + x) * 4;
    std::array<int, 4> out = {rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
    return out;
  }

  bool near(int got, int want) {
    return std::abs(got - want) <= 2;
  }

  OkPixelPass::Settings flat() {
    OkPixelPass::Settings settings;
    settings.ambient = 0.25f;
    settings.bands   = 3;
    settings.outline = false;
    settings.keyColor.fill(1.0f);
    return settings;
  }

}  // namespace

TEST_CASE("The defaults are three bands, a 1 px outline, 16 colours",
          "[pixel-pass]") {
  OkPixelPass::Settings settings;
  REQUIRE(settings.bands == 3);
  REQUIRE(settings.outline);
  REQUIRE(settings.outlineFromPalette);
  REQUIRE(settings.palette.getSize() == 0);
  REQUIRE(OkPixelPass::DEFAULT_PALETTE_SIZE == 16);
}

TEST_CASE("Light is cut into bands", "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkPixelPass::Settings   settings = flat();

  SECTION("facing the light: the top band, the full colour") {
    settings.keyDirection = {0.0f, 0.0f, -1.0f};
    REQUIRE(near(at(draw(pass, settings, objects), 4, 4)[0], 204));
  }
  SECTION("at sixty degrees: the middle band") {
    // A lambert of exactly 0.5: band 1 of 0..2, half way up from ambient.
    settings.keyDirection = {-0.8660254f, 0.0f, -0.5f};
    REQUIRE(near(at(draw(pass, settings, objects), 4, 4)[0], 128));
  }
  SECTION("edge on: the ambient band") {
    settings.keyDirection = {1.0f, 0.0f, 0.0f};
    REQUIRE(near(at(draw(pass, settings, objects), 4, 4)[0], 51));
  }
  delete grey;
}

TEST_CASE("The key light is in world space, not the camera's", "[pixel-pass]") {
  TestGLFWContext context;
  OkPixelPass     pass;
  OkItem         *grey = quad("grey", 2.0f, 0.0f, 0.8f, 0.8f, 0.8f);
  // The quad turned sixty degrees about Y, and the camera turned with it
  // so it still sees the quad face on.
  glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(60.0f),
                               glm::vec3(0.0f, 1.0f, 0.0f));
  grey->setLocalMatrix(turn);
  glm::vec3 normal(turn * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
  glm::mat4 view =
      glm::lookAt(normal * 3.0f, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  glm::mat4 proj = glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 10.0f);
  OkPixelPass::Settings settings = flat();
  // Straight onto the quad in the world: the top band. Read in the
  // camera's space it would meet the quad at sixty degrees instead.
  settings.keyDirection = {-normal.x, -normal.y, -normal.z};
  OkRenderTarget target;
  target.resize(SIDE, SIDE);
  std::vector<OkObject *> objects(1, grey);
  REQUIRE(pass.render(target, glm::value_ptr(view), glm::value_ptr(proj),
                      objects.data(), objects.size(), settings));
  std::vector<unsigned char> rgba;
  REQUIRE(target.readPixels(rgba));
  REQUIRE(near(at(rgba, 4, 4)[0], 204));
  delete grey;
}

TEST_CASE("Empty pixels are transparent and covered ones solid",
          "[pixel-pass]") {
  TestGLFWContext            context;
  OkPixelPass                pass;
  OkItem                    *small = quad("small", 0.5f, -1.0f, 1, 1, 1);
  std::vector<OkObject *>    objects(1, small);
  std::vector<unsigned char> rgba = draw(pass, flat(), objects);
  REQUIRE(at(rgba, 0, 0)[3] == 0);
  REQUIRE(at(rgba, 4, 4)[3] == 255);
  delete small;
}

TEST_CASE("Colours are snapped to the palette", "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkPixelPass::Settings   settings = flat();
  settings.palette.addColor(0.0f, 0.0f, 0.0f);
  settings.palette.addColor(0.5f, 0.5f, 0.5f);
  settings.palette.addColor(1.0f, 1.0f, 1.0f);

  settings.keyDirection = {0.0f, 0.0f, -1.0f};  // 0.8: nearest is white
  REQUIRE(at(draw(pass, settings, objects), 4, 4)[0] == 255);
  settings.keyDirection = {1.0f, 0.0f, 0.0f};  // 0.2: nearest is black
  REQUIRE(at(draw(pass, settings, objects), 4, 4)[0] == 0);
  delete grey;
}

TEST_CASE("A texture is sampled for the surface colour", "[pixel-pass]") {
  TestGLFWContext              context;
  OkPixelPass                  pass;
  OkItem                      *tile = quad("tile", 2.0f, -1.0f, 1, 1, 1);
  std::array<unsigned char, 4> blue = {0, 0, 255, 255};
  OkTexture                   *texture =
      OkTextureHandler::getInstance()->createTextureFromRawData(
          "pixel-pass-blue", blue.data(), 1, 1, 4);
  tile->setTexture("pixel-pass-blue", texture);
  OkTextureHandler::getInstance()->removeReference("pixel-pass-blue");
  std::vector<OkObject *> objects(1, tile);
  OkPixelPass::Settings   settings = flat();
  settings.keyDirection            = {0.0f, 0.0f, -1.0f};
  std::array<int, 4> pixel         = at(draw(pass, settings, objects), 4, 4);
  REQUIRE(pixel[0] == 0);
  REQUIRE(near(pixel[2], 255));
  delete tile;
}

TEST_CASE("The pass puts back the state it found", "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkConfig::setBool("graphics.wireframe", true);
  glEnable(GL_CULL_FACE);
  glDepthFunc(GL_LESS);
  draw(pass, flat(), objects);
  REQUIRE(OkConfig::getBool("graphics.wireframe"));
  REQUIRE(glIsEnabled(GL_CULL_FACE) == GL_TRUE);
  GLint framebuffer = -1;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  REQUIRE(framebuffer == 0);
  GLint depthFunc = 0;
  glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
  REQUIRE(depthFunc == GL_LESS);
  OkConfig::setBool("graphics.wireframe", false);
  glDisable(GL_CULL_FACE);
  delete grey;
}

TEST_CASE("A blended material is drawn solid, lit like any other",
          "[pixel-pass]") {
  TestGLFWContext context;
  OkPixelPass     pass;
  OkItem         *pane = quad("pane", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  pane->setBlendMode(OK_BLEND_ALPHA);
  pane->setOpacity(0.9f);
  std::vector<OkObject *> objects(1, pane);
  OkPixelPass::Settings   settings = flat();
  settings.keyDirection            = {0.0f, 0.0f, -1.0f};
  std::array<int, 4> pixel         = at(draw(pass, settings, objects), 4, 4);
  // Blended, the normal and id target kept its clear value: ambient.
  REQUIRE(near(pixel[0], 204));
  REQUIRE(pixel[3] == 255);
  REQUIRE_FALSE(OkItem::inOpaquePass());
  delete pane;
}
