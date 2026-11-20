// tests/ok-render-target-read-test.cpp
#include "okinawa/render/render_target.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace {
  void fill(OkRenderTarget &target, float r, float g, float b) {
    target.bind();
    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    target.unbind();
  }
}  // namespace

TEST_CASE("A render target is read back with its top row first",
          "[render-target]") {
  TestGLFWContext ctx;
  OkRenderTarget  target;
  REQUIRE(target.resize(4, 2));
  fill(target, 1.0f, 0.0f, 0.0f);
  std::vector<unsigned char> px;
  REQUIRE(target.readPixels(px));
  REQUIRE(px.size() == 4 * 2 * 4);
  REQUIRE(px[0] == 255);
  REQUIRE(px[1] == 0);
  REQUIRE(px[3] == 255);
}

TEST_CASE("Render targets are found by name while they live",
          "[render-target]") {
  TestGLFWContext ctx;
  {
    OkRenderTarget a;
    OkRenderTarget b;
    REQUIRE(a.setName("view.front"));
    REQUIRE_FALSE(b.setName("view.front"));  // taken
    REQUIRE(b.setName("view.side"));
    REQUIRE(OkRenderTarget::findByName("view.front") == &a);
    REQUIRE(OkRenderTarget::names().size() == 2);
    REQUIRE(a.setName("view.top"));  // renaming frees the old name
    REQUIRE(OkRenderTarget::findByName("view.front") == nullptr);
  }
  REQUIRE(OkRenderTarget::findByName("view.top") == nullptr);
  REQUIRE(OkRenderTarget::names().empty());
}

TEST_CASE("Reading a render target restores the bound framebuffer",
          "[render-target]") {
  TestGLFWContext ctx;
  OkRenderTarget  a;
  OkRenderTarget  b;
  REQUIRE(a.resize(4, 2));
  REQUIRE(b.resize(4, 2));
  fill(b, 0.0f, 1.0f, 0.0f);

  a.bind();
  GLint before = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &before);
  GLint alignmentBefore = 0;
  glGetIntegerv(GL_PACK_ALIGNMENT, &alignmentBefore);

  std::vector<unsigned char> px;
  REQUIRE(b.readPixels(px));

  GLint after = -1;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &after);
  GLint alignmentAfter = -1;
  glGetIntegerv(GL_PACK_ALIGNMENT, &alignmentAfter);
  a.unbind();

  REQUIRE(after == before);
  REQUIRE(alignmentAfter == alignmentBefore);
  REQUIRE(px[1] == 255);
}

TEST_CASE("An invalid or unnamed render target reads nothing",
          "[render-target]") {
  TestGLFWContext            ctx;
  OkRenderTarget             target;
  std::vector<unsigned char> px;
  REQUIRE_FALSE(target.readPixels(px));
  REQUIRE(target.getName().empty());
  REQUIRE(target.setName(""));
}
