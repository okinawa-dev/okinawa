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

TEST_CASE("A reserved outline colour is kept off the fill", "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  // Covers pixels 2..5 both ways, nearest the palette's black.
  OkItem *square = quadItem("square", -0.5f, -0.5f, 0.5f, 0.5f, -1.0f);
  square->setFillColor(0.1f, 0.1f, 0.1f);
  std::vector<OkObject *> objects(1, square);

  OkPixelPass::Settings settings = blueOutline();
  settings.outlineFromPalette    = true;
  settings.palette.addColor(1.0f, 1.0f, 1.0f);
  settings.palette.addColor(0.0f, 0.0f, 0.0f);  // the darkest
  settings.palette.addColor(0.5f, 0.5f, 0.5f);

  // Off by default: the fill merges with the outline.
  REQUIRE_FALSE(settings.reserveOutline);
  std::vector<unsigned char> rgba = draw(settings, objects);
  size_t                     in   = (static_cast<size_t>(3) * SIDE + 3) * 4;
  REQUIRE(rgba[in] == 0);
  REQUIRE(rgba[in + 3] == 255);

  settings.reserveOutline = true;
  rgba                    = draw(settings, objects);
  for (int y = 2; y <= 5; y++) {
    for (int x = 2; x <= 5; x++) {
      size_t i    = (static_cast<size_t>(y) * SIDE + x) * 4;
      bool   edge = x == 2 || x == 5 || y == 2 || y == 5;
      REQUIRE(rgba[i + 3] == 255);
      REQUIRE(rgba[i] == (edge ? 0 : 128));
      REQUIRE(rgba[i + 1] == (edge ? 0 : 128));
    }
  }
  delete square;
}

TEST_CASE("A one pixel wide feature can keep its colour", "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  // Column 3 only, rows 2..5.
  OkItem *thin = quadItem("thin", -0.25f, -0.5f, 0.0f, 0.5f, -1.0f);
  // Columns 2..4, rows 2..5.
  OkItem *wide = quadItem("wide", -0.5f, -0.5f, 0.25f, 0.5f, -1.0f);
  std::vector<OkObject *> thinOnly(1, thin);
  std::vector<OkObject *> wideOnly(1, wide);

  OkPixelPass::Settings settings = blueOutline();
  REQUIRE_FALSE(settings.thinKeepsColor);
  std::vector<unsigned char> rgba = draw(settings, thinOnly);
  for (int y = 2; y <= 5; y++) {
    REQUIRE(isOutline(rgba, 3, y));
  }

  settings.thinKeepsColor = true;
  rgba                    = draw(settings, thinOnly);
  for (int y = 2; y <= 5; y++) {
    REQUIRE(isRed(rgba, 3, y));
  }
  REQUIRE(isEmpty(rgba, 2, 3));
  REQUIRE(isEmpty(rgba, 4, 3));

  rgba = draw(settings, wideOnly);
  REQUIRE(isOutline(rgba, 2, 3));
  REQUIRE(isOutline(rgba, 4, 3));
  REQUIRE(isRed(rgba, 3, 3));
  REQUIRE(isOutline(rgba, 3, 2));
  REQUIRE(isOutline(rgba, 3, 5));
  delete thin;
  delete wide;
}

TEST_CASE("The outline can be the silhouette alone", "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  std::vector<float>        v;
  std::vector<unsigned int> faces;
  addQuad(&v, &faces, -1.0f, -1.0f, 1.0f, 1.0f, -3.0f);  // far, pixels 0..7
  addQuad(&v, &faces, 0.0f, -1.0f, 1.0f, 1.0f, -1.0f);   // near, right half
  OkItem *folded = itemOf("folded", v, faces);
  OkItem *back   = quadItem("back", -0.75f, -0.75f, 0.75f, 0.75f, -1.0f);
  OkItem *front  = quadItem("front", 0.0f, -0.75f, 0.75f, 0.75f, -0.99f);
  std::vector<OkObject *> one(1, folded);
  std::vector<OkObject *> two;
  two.push_back(back);
  two.push_back(front);

  OkPixelPass::Settings settings = blueOutline();
  REQUIRE(settings.interiorEdges);  // folds and objects by default
  std::vector<unsigned char> rgba = draw(settings, one);
  REQUIRE(isOutline(rgba, 3, 3));
  rgba = draw(settings, two);
  REQUIRE(isOutline(rgba, 3, 3));

  settings.interiorEdges = false;
  rgba                   = draw(settings, one);
  REQUIRE(isRed(rgba, 3, 3));  // the fold is not drawn
  REQUIRE(isRed(rgba, 4, 3));
  REQUIRE(isOutline(rgba, 0, 3));  // the silhouette still is
  REQUIRE(isOutline(rgba, 7, 3));
  REQUIRE(isOutline(rgba, 3, 0));
  rgba = draw(settings, two);
  REQUIRE(isRed(rgba, 3, 3));  // nor where the objects meet
  REQUIRE(isOutline(rgba, 1, 3));
  REQUIRE(isOutline(rgba, 6, 3));
  delete folded;
  delete back;
  delete front;
}

TEST_CASE("One object's pixels can be kept alone, the others hiding it",
          "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  // Object 1, near, over the left half; object 2, far, everywhere.
  OkItem *near = quadItem("near", -2.0f, -2.0f, 0.0f, 2.0f, -1.0f);
  OkItem *far  = quadItem("far", -2.0f, -2.0f, 2.0f, 2.0f, -2.0f);
  std::vector<OkObject *> two;
  two.push_back(near);
  two.push_back(far);
  OkPixelPass::Settings      settings = blueOutline();
  std::vector<unsigned char> all      = draw(settings, two);
  REQUIRE(settings.onlyObject == 0);  // every object by default
  settings.onlyObject              = 2;
  std::vector<unsigned char> back  = draw(settings, two);
  settings.onlyObject              = 1;
  std::vector<unsigned char> front = draw(settings, two);
  for (int y = 0; y < SIDE; y++) {
    for (int x = 0; x < SIDE; x++) {
      size_t i = (static_cast<size_t>(y) * SIDE + x) * 4;
      // The left half is the near object's: hidden in the far one's
      // pixels, kept as the full render drew it in its own. The other
      // object's pixels next to a kept one are kept too, as the full
      // render drew them (the edge where the two meet); the rest empty.
      const std::vector<unsigned char> &kept  = x < SIDE / 2 ? front : back;
      const std::vector<unsigned char> &other = x < SIDE / 2 ? back : front;
      for (int k = 0; k < 4; k++) {
        REQUIRE(kept[i + k] == all[i + k]);
      }
      bool meets = x == SIDE / 2 - 1 || x == SIDE / 2;
      if (meets) {
        for (int k = 0; k < 4; k++) {
          REQUIRE(other[i + k] == all[i + k]);
        }
      } else {
        REQUIRE(isEmpty(other, x, y));
      }
    }
  }
  delete near;
  delete far;
}

TEST_CASE("A layer laid over the rest drawn alone is the full render",
          "[pixel-outline]") {
  TestGLFWContext context;
  OkConfig::setBool("graphics.textures", true);
  // A body and a smaller prop over its right edge and past it, the prop
  // in front of the body and then behind it; with every edge outlined and
  // with the silhouette alone. The body drawn alone with the prop's layer
  // over it (the layer's pixels where it has any) is what the two drawn
  // together give, pixel for pixel: where they meet, the line the full
  // render draws, on whichever side it draws it.
  float depths[2] = {-1.0f, -3.0f};
  for (int d = 0; d < 2; d++) {
    for (int interior = 0; interior < 2; interior++) {
      OkItem *body = quadItem("body", -0.75f, -0.75f, 0.5f, 0.75f, -2.0f);
      OkItem *prop = quadItem("prop", 0.0f, -0.25f, 1.0f, 0.25f, depths[d]);
      std::vector<OkObject *> both;
      both.push_back(body);
      both.push_back(prop);
      std::vector<OkObject *> alone(1, body);
      OkPixelPass::Settings   settings    = blueOutline();
      settings.interiorEdges              = interior == 1;
      std::vector<unsigned char> together = draw(settings, both);
      std::vector<unsigned char> under    = draw(settings, alone);
      settings.onlyObject                 = 2;
      std::vector<unsigned char> layer    = draw(settings, both);
      for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
          size_t i = (static_cast<size_t>(y) * SIDE + x) * 4;
          const std::vector<unsigned char> &top =
              isEmpty(layer, x, y) ? under : layer;
          for (int k = 0; k < 4; k++) {
            INFO("prop depth " << depths[d] << ", interior edges " << interior
                               << ", pixel " << x << ", " << y);
            REQUIRE(top[i + k] == together[i + k]);
          }
        }
      }
      delete body;
      delete prop;
    }
  }
}
