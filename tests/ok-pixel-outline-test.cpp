// tests/ok-pixel-outline-test.cpp
#include "okinawa/config/config.hpp"
#include "okinawa/core/object.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/render/palette.hpp"
#include "okinawa/render/pixel_pass.hpp"
#include "okinawa/render/render_target.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

// Where the 1 px outline lands. An 8 x 8 target over -1..1; each pixel
// is a quarter of a unit. Red surfaces lit head on; the outline is pure
// blue so it cannot be mistaken for a lit pixel.

namespace {

  const int SIDE = 8;

  // Quads facing +z, from (x0, y0) to (x1, y1) at depth z, appended to
  // one vertex and index list.
  void addQuad(std::vector<float> *v, std::vector<unsigned int> *faces,
               float x0, float y0, float x1, float y1, float z) {
    unsigned int base  = static_cast<unsigned int>(v->size() / 5);
    float        xs[4] = {x0, x1, x1, x0};
    float        ys[4] = {y0, y0, y1, y1};
    for (int i = 0; i < 4; i++) {
      v->push_back(xs[i]);
      v->push_back(ys[i]);
      v->push_back(z);
      v->push_back(0.0f);
      v->push_back(0.0f);
    }
    unsigned int order[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; i++) {
      faces->push_back(base + order[i]);
    }
  }

  OkItem *itemOf(const std::string &name, const std::vector<float> &v,
                 const std::vector<unsigned int> &faces) {
    std::vector<float>        vertices = v;
    std::vector<unsigned int> indices  = faces;
    OkItem                   *item =
        new OkItem(name, vertices.data(), static_cast<long>(vertices.size()),
                   indices.data(), static_cast<long>(indices.size()));
    item->setFillColor(1.0f, 0.0f, 0.0f);
    item->updateTransform();
    return item;
  }

  OkItem *quadItem(const std::string &name, float x0, float y0, float x1,
                   float y1, float z) {
    std::vector<float>        v;
    std::vector<unsigned int> faces;
    addQuad(&v, &faces, x0, y0, x1, y1, z);
    return itemOf(name, v, faces);
  }

  OkPixelPass::Settings blueOutline() {
    OkPixelPass::Settings settings;
    settings.keyDirection       = {0.0f, 0.0f, -1.0f};
    settings.outline            = true;
    settings.outlineFromPalette = false;
    settings.outlineColor       = {0.0f, 0.0f, 1.0f};
    settings.depthEdge          = 0.1f;
    return settings;
  }

  std::vector<unsigned char> draw(const OkPixelPass::Settings   &settings,
                                  const std::vector<OkObject *> &objects) {
    OkPixelPass    pass;
    OkRenderTarget target;
    target.resize(SIDE, SIDE);
    glm::mat4 view = glm::mat4(1.0f);
    glm::mat4 proj = glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 10.0f);
    REQUIRE(pass.render(target, glm::value_ptr(view), glm::value_ptr(proj),
                        objects.data(), objects.size(), settings));
    std::vector<unsigned char> rgba;
    REQUIRE(target.readPixels(rgba));
    return rgba;
  }

  bool isOutline(const std::vector<unsigned char> &rgba, int x, int y) {
    size_t i = (static_cast<size_t>(y) * SIDE + x) * 4;
    return rgba[i] == 0 && rgba[i + 2] == 255 && rgba[i + 3] == 255;
  }

  bool isRed(const std::vector<unsigned char> &rgba, int x, int y) {
    size_t i = (static_cast<size_t>(y) * SIDE + x) * 4;
    return rgba[i] == 255 && rgba[i + 2] == 0 && rgba[i + 3] == 255;
  }

  bool isEmpty(const std::vector<unsigned char> &rgba, int x, int y) {
    size_t i = (static_cast<size_t>(y) * SIDE + x) * 4;
    return rgba[i + 3] == 0;
  }

}  // namespace

TEST_CASE("The silhouette is outlined inside, one pixel thick",
          "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  // Covers pixels 2..5 both ways.
  OkItem *square = quadItem("square", -0.5f, -0.5f, 0.5f, 0.5f, -1.0f);
  std::vector<OkObject *>    objects(1, square);
  std::vector<unsigned char> rgba = draw(blueOutline(), objects);
  REQUIRE(isOutline(rgba, 2, 3));
  REQUIRE(isOutline(rgba, 5, 4));
  REQUIRE(isOutline(rgba, 3, 2));
  REQUIRE(isRed(rgba, 3, 3));
  REQUIRE(isRed(rgba, 4, 4));
  REQUIRE(isEmpty(rgba, 1, 3));
  delete square;
}

TEST_CASE("A fold in depth within one object is outlined on its far side",
          "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  std::vector<float>        v;
  std::vector<unsigned int> faces;
  addQuad(&v, &faces, -2.0f, -2.0f, 2.0f, 2.0f, -3.0f);  // far, everywhere
  addQuad(&v, &faces, 0.0f, -2.0f, 2.0f, 2.0f, -1.0f);   // near, right half
  OkItem                 *folded = itemOf("folded", v, faces);
  std::vector<OkObject *> objects(1, folded);

  OkPixelPass::Settings      settings = blueOutline();
  std::vector<unsigned char> rgba     = draw(settings, objects);
  REQUIRE(isOutline(rgba, 3, 3));  // the far pixel beside the near one
  REQUIRE(isRed(rgba, 4, 3));      // the near one keeps its colour
  REQUIRE(isRed(rgba, 2, 3));

  settings.depthEdge = 5.0f;  // a step of 2 is no longer a fold
  rgba               = draw(settings, objects);
  REQUIRE(isRed(rgba, 3, 3));
  delete folded;
}

TEST_CASE("Two objects touching are told apart however close in depth",
          "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  OkItem *back  = quadItem("back", -2.0f, -2.0f, 2.0f, 2.0f, -1.0f);
  OkItem *front = quadItem("front", 0.0f, -2.0f, 2.0f, 2.0f, -0.99f);
  std::vector<OkObject *> two;
  two.push_back(back);
  two.push_back(front);
  std::vector<unsigned char> rgba = draw(blueOutline(), two);
  REQUIRE(isOutline(rgba, 3, 3));
  REQUIRE(isRed(rgba, 4, 3));

  // The same two quads as ONE object: 0.01 apart is no edge at all.
  std::vector<float>        v;
  std::vector<unsigned int> faces;
  addQuad(&v, &faces, -2.0f, -2.0f, 2.0f, 2.0f, -1.0f);
  addQuad(&v, &faces, 0.0f, -2.0f, 2.0f, 2.0f, -0.99f);
  OkItem                 *merged = itemOf("merged", v, faces);
  std::vector<OkObject *> one(1, merged);
  rgba = draw(blueOutline(), one);
  REQUIRE(isRed(rgba, 3, 3));
  delete back;
  delete front;
  delete merged;
}

TEST_CASE("The outline is the palette's darkest colour by default",
          "[pixel-outline]") {
  OkPixelPass::Settings settings;
  REQUIRE(OkPixelPass::outlineColorFor(settings) == settings.outlineColor);
  settings.palette.addColor(1.0f, 1.0f, 1.0f);
  settings.palette.addColor(0.2f, 0.1f, 0.3f);
  std::array<float, 3> darkest = settings.palette.getColor(1);
  REQUIRE(OkPixelPass::outlineColorFor(settings) == darkest);
  settings.outlineFromPalette = false;
  REQUIRE(OkPixelPass::outlineColorFor(settings) == settings.outlineColor);
}
