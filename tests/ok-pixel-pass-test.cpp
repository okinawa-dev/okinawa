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
#include <limits>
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

  // What is bound on unit 0 when it is drawn, and what the pass says
  // its white texture is at that moment.
  class TextureProbe : public OkObject {
  public:
    explicit TextureProbe(const std::string &name) : OkObject(name) {
      this->bound = -1;
      this->white = 0;
    }

    GLint        bound;
    unsigned int white;

  protected:
    void drawSelf() override {
      glActiveTexture(GL_TEXTURE0);
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
      white = OkItem::getPassWhiteTexture();
    }
    void stepSelf(float) override {}
    void updateTransformSelf() override {}
  };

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

TEST_CASE("The pass stops at a stage", "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkPixelPass::Settings   settings = flat();
  // A lambert of 0.7: banded in three it is the top band, smooth it is
  // not. The bands are set here, not taken from flat()'s defaults.
  settings.keyDirection = {-0.71414284f, 0.0f, -0.7f};
  settings.bands        = 3;
  REQUIRE(OkPixelPass::Settings().stage == OkPixelPass::Stage::FULL);
  REQUIRE(static_cast<int>(OkPixelPass::Stage::LIT) == 0);
  REQUIRE(static_cast<int>(OkPixelPass::Stage::BANDS) == 1);
  REQUIRE(static_cast<int>(OkPixelPass::Stage::PALETTE) == 2);
  REQUIRE(static_cast<int>(OkPixelPass::Stage::FULL) == 3);

  SECTION("lit: the light as it falls, no bands") {
    settings.stage = OkPixelPass::Stage::LIT;
    // (0.25 + 0.75 * 0.7) * 0.8 = 0.62
    REQUIRE(near(at(draw(pass, settings, objects), 4, 4)[0], 158));
  }
  SECTION("bands: the top band") {
    settings.stage = OkPixelPass::Stage::BANDS;
    REQUIRE(near(at(draw(pass, settings, objects), 4, 4)[0], 204));
  }
  SECTION("palette and outline") {
    settings.outline = true;
    settings.palette.addColor(0.1f, 0.1f, 0.1f);
    settings.palette.addColor(0.75f, 0.75f, 0.75f);
    settings.stage                  = OkPixelPass::Stage::FULL;
    std::vector<unsigned char> full = draw(pass, settings, objects);
    REQUIRE(near(at(full, 0, 0)[0], 26));   // the silhouette's outline
    REQUIRE(near(at(full, 4, 4)[0], 191));  // the fill, snapped
    settings.stage                    = OkPixelPass::Stage::BANDS;
    std::vector<unsigned char> banded = draw(pass, settings, objects);
    REQUIRE(near(at(banded, 0, 0)[0], 204));  // no palette, no outline
    settings.stage                     = OkPixelPass::Stage::PALETTE;
    std::vector<unsigned char> snapped = draw(pass, settings, objects);
    REQUIRE(near(at(snapped, 0, 0)[0], 191));  // no outline yet
    settings.stage                 = OkPixelPass::Stage::LIT;
    std::vector<unsigned char> lit = draw(pass, settings, objects);
    REQUIRE(near(at(lit, 0, 0)[0], 158));  // neither palette nor outline
  }
  SECTION("palette with the outline off") {
    settings.outline = false;
    settings.palette.addColor(0.1f, 0.1f, 0.1f);
    settings.palette.addColor(0.75f, 0.75f, 0.75f);
    settings.stage                     = OkPixelPass::Stage::PALETTE;
    std::vector<unsigned char> snapped = draw(pass, settings, objects);
    REQUIRE(near(at(snapped, 0, 0)[0], 191));  // snapped, no outline
    REQUIRE(near(at(snapped, 4, 4)[0], 191));
    settings.stage                  = OkPixelPass::Stage::FULL;
    std::vector<unsigned char> full = draw(pass, settings, objects);
    REQUIRE(full == snapped);  // with no outline, full is the palette stage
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

  // Made first: making a target binds framebuffers of its own.
  OkRenderTarget target;
  target.resize(SIDE, SIDE);
  // The caller's own framebuffer, viewport, program, VAO and textures.
  OkRenderTarget callerTarget;
  callerTarget.resize(16, 16);
  callerTarget.bind();
  GLint callerFramebuffer = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &callerFramebuffer);
  REQUIRE(callerFramebuffer != 0);
  glViewport(1, 2, 7, 5);
  GLuint      program = glCreateProgram();
  GLuint      vertex  = glCreateShader(GL_VERTEX_SHADER);
  const char *source = "#version 410\nvoid main() { gl_Position = vec4(0.0); }";
  glShaderSource(vertex, 1, &source, nullptr);
  glCompileShader(vertex);
  glAttachShader(program, vertex);
  glLinkProgram(program);
  glUseProgram(program);
  GLuint vao = 0;
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  std::array<GLuint, 3> textures = {0, 0, 0};
  glGenTextures(3, textures.data());
  for (int unit = 0; unit < 3; unit++) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, textures[static_cast<size_t>(unit)]);
  }
  glActiveTexture(GL_TEXTURE2);
  OkConfig::setBool("graphics.wireframe", true);
  glEnable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glEnable(GL_SCISSOR_TEST);
  glScissor(0, 0, 4, 4);
  glDepthMask(GL_FALSE);
  glDepthFunc(GL_LEQUAL);

  glm::mat4 view = glm::mat4(1.0f);
  glm::mat4 proj = glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 10.0f);
  REQUIRE(pass.render(target, glm::value_ptr(view), glm::value_ptr(proj),
                      objects.data(), objects.size(), flat()));

  REQUIRE(OkConfig::getBool("graphics.wireframe"));
  REQUIRE(glIsEnabled(GL_CULL_FACE) == GL_TRUE);
  REQUIRE(glIsEnabled(GL_BLEND) == GL_TRUE);
  REQUIRE(glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE);
  GLint framebuffer = -1;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  REQUIRE(framebuffer == callerFramebuffer);
  std::array<GLint, 4> viewport = {0, 0, 0, 0};
  glGetIntegerv(GL_VIEWPORT, viewport.data());
  REQUIRE(viewport[0] == 1);
  REQUIRE(viewport[1] == 2);
  REQUIRE(viewport[2] == 7);
  REQUIRE(viewport[3] == 5);
  GLint current = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &current);
  REQUIRE(current == static_cast<GLint>(program));
  GLint boundVao = 0;
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &boundVao);
  REQUIRE(boundVao == static_cast<GLint>(vao));
  GLboolean depthMask = GL_TRUE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
  REQUIRE(depthMask == GL_FALSE);
  GLint depthFunc = 0;
  glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
  REQUIRE(depthFunc == GL_LEQUAL);
  GLint activeUnit = 0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &activeUnit);
  REQUIRE(activeUnit == GL_TEXTURE2);
  for (int unit = 0; unit < 3; unit++) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    GLint bound = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    REQUIRE(bound == static_cast<GLint>(textures[static_cast<size_t>(unit)]));
    GLint sampler = -1;
    glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    REQUIRE(sampler == 0);
  }

  glActiveTexture(GL_TEXTURE0);
  glDeleteTextures(3, textures.data());
  glBindVertexArray(0);
  glDeleteVertexArrays(1, &vao);
  glUseProgram(0);
  glDeleteShader(vertex);
  glDeleteProgram(program);
  callerTarget.unbind();
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_CULL_FACE);
  glDepthMask(GL_TRUE);
  glDepthFunc(GL_LESS);
  OkConfig::setBool("graphics.wireframe", false);
  // And the scissor (0, 0, 4, 4) did not cut the sprite. Read with the
  // switches off: the read back is itself cut by a scissor.
  std::vector<unsigned char> rgba;
  REQUIRE(target.readPixels(rgba));
  REQUIRE(at(rgba, 7, 0)[3] == 255);
  delete grey;
}

TEST_CASE("An atlas is read texel by texel, never blended across cells",
          "[pixel-pass]") {
  TestGLFWContext context;
  OkPixelPass     pass;
  OkItem         *tile = quad("atlas", 1.0f, -1.0f, 1, 1, 1);
  // Two cells, red then blue: eight pixels across two texels.
  std::array<unsigned char, 8> cells = {255, 0, 0, 255, 0, 0, 255, 255};
  OkTexture                   *texture =
      OkTextureHandler::getInstance()->createTextureFromRawData(
          "pixel-pass-atlas", cells.data(), 2, 1, 4);
  tile->setTexture("pixel-pass-atlas", texture);
  OkTextureHandler::getInstance()->removeReference("pixel-pass-atlas");
  std::vector<OkObject *> objects(1, tile);
  OkPixelPass::Settings   settings = flat();
  settings.keyDirection            = {0.0f, 0.0f, -1.0f};
  std::vector<unsigned char> rgba  = draw(pass, settings, objects);
  for (int x = 0; x < SIDE; x++) {
    std::array<int, 4> pixel = at(rgba, x, 4);
    INFO("x " << x << ": " << pixel[0] << ", " << pixel[2]);
    bool red  = pixel[0] > 240 && pixel[2] < 10;
    bool blue = pixel[2] > 240 && pixel[0] < 10;
    REQUIRE((x < SIDE / 2 ? red : blue));
  }
  delete tile;
}

TEST_CASE("A key light with no direction falls back to the default",
          "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkPixelPass::Settings   fallback = flat();
  OkPixelPass::Settings   zero     = flat();
  zero.keyDirection                = {0.0f, 0.0f, 0.0f};
  std::array<int, 4> want          = at(draw(pass, fallback, objects), 4, 4);
  std::array<int, 4> got           = at(draw(pass, zero, objects), 4, 4);
  REQUIRE(got == want);
  REQUIRE(got[3] == 255);
  delete grey;
}

TEST_CASE("A key light that is not a number falls back like one of none",
          "[pixel-pass]") {
  TestGLFWContext         context;
  OkPixelPass             pass;
  OkItem                 *grey = quad("grey", 2.0f, -1.0f, 0.8f, 0.8f, 0.8f);
  std::vector<OkObject *> objects(1, grey);
  OkPixelPass::Settings   fallback = flat();
  OkPixelPass::Settings   broken   = flat();
  float                   nan      = std::numeric_limits<float>::quiet_NaN();
  // A NaN compares false with everything: "shorter than nothing" did not
  // catch it, and the light was a NaN.
  broken.keyDirection     = {nan, 0.0f, -1.0f};
  std::array<int, 4> want = at(draw(pass, fallback, objects), 4, 4);
  std::array<int, 4> got  = at(draw(pass, broken, objects), 4, 4);
  REQUIRE(got == want);
  REQUIRE(got[3] == 255);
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

TEST_CASE("An untextured item after a textured one samples the white texture",
          "[pixel-pass]") {
  TestGLFWContext              context;
  OkPixelPass                  pass;
  OkItem                      *tile = quad("tile", 2.0f, -2.0f, 1, 1, 1);
  std::array<unsigned char, 4> blue = {0, 0, 255, 255};
  OkTexture                   *texture =
      OkTextureHandler::getInstance()->createTextureFromRawData(
          "pixel-pass-blue-2", blue.data(), 1, 1, 4);
  tile->setTexture("pixel-pass-blue-2", texture);
  OkTextureHandler::getInstance()->removeReference("pixel-pass-blue-2");
  // A textured item leaves texture 0 bound when it is done.
  // 1. The next object of the pass, and 2. an untextured child of a
  // textured item: both must find the white texture, never texture 0.
  TextureProbe *afterTile  = new TextureProbe("after-tile");
  OkItem       *plain      = quad("plain", 1.0f, -1.5f, 0.8f, 0.8f, 0.8f);
  TextureProbe *afterPlain = new TextureProbe("after-plain");
  OkItem       *parent     = quad("parent", 0.5f, -1.2f, 1, 1, 1);
  OkTexture    *parentTex =
      OkTextureHandler::getInstance()->createTextureFromRawData(
          "pixel-pass-blue-3", blue.data(), 1, 1, 4);
  parent->setTexture("pixel-pass-blue-3", parentTex);
  OkTextureHandler::getInstance()->removeReference("pixel-pass-blue-3");
  OkItem       *child      = quad("child", 0.25f, -1.1f, 0.8f, 0.8f, 0.8f);
  TextureProbe *afterChild = new TextureProbe("after-child");
  parent->attach(child);
  child->attach(afterChild);
  plain->attach(afterPlain);
  std::vector<OkObject *> objects;
  objects.push_back(tile);
  objects.push_back(afterTile);
  objects.push_back(plain);
  objects.push_back(parent);
  draw(pass, flat(), objects);

  REQUIRE(afterTile->white != 0);
  REQUIRE(afterTile->bound == static_cast<GLint>(afterTile->white));
  REQUIRE(afterPlain->bound == static_cast<GLint>(afterPlain->white));
  REQUIRE(afterChild->bound == static_cast<GLint>(afterChild->white));
  // Outside the pass there is none.
  REQUIRE(OkItem::getPassWhiteTexture() == 0);
  delete afterChild;
  delete child;
  delete parent;
  delete afterPlain;
  delete plain;
  delete afterTile;
  delete tile;
}
