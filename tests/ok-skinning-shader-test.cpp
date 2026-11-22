// tests/ok-skinning-shader-test.cpp
#include "okinawa/shaders/shaders.hpp"
#include "okinawa/utils/assets.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>

// The skinning inputs have fixed places: OkSkinnedItem points its
// buffer at locations 8 and 9, and sends the matrices by name. A shader
// that moved them would draw every skinned item at rest, silently.

namespace {

  void requireSkinning(const std::string &vertex, const std::string &fragment) {
    GLuint program =
        OkShader::createProgram(OkAssets::loadShaderSource(vertex),
                                OkAssets::loadShaderSource(fragment));
    REQUIRE(program != 0);
    REQUIRE(glGetAttribLocation(program, "aJoints") == 8);
    REQUIRE(glGetAttribLocation(program, "aWeights") == 9);
    REQUIRE(glGetUniformLocation(program, "skinned") != -1);
    REQUIRE(glGetUniformLocation(program, "skinMatrices") != -1);
    glDeleteProgram(program);
  }

}  // namespace

TEST_CASE("The world vertex stage takes bone weights and skin matrices",
          "[skinning-shader]") {
  TestGLFWContext context;
  requireSkinning("world.vert.glsl", "world.frag.glsl");
}

TEST_CASE("The shadow stage skins too, so a posed body casts its own shadow",
          "[skinning-shader]") {
  TestGLFWContext context;
  requireSkinning("shadow.vert.glsl", "shadow.frag.glsl");
}

TEST_CASE("The vertex stage has room for the skin matrices",
          "[skinning-shader]") {
  TestGLFWContext context;
  GLint           components = 0;
  glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &components);
  // 128 matrices of 16 floats, plus the world stage's own uniforms.
  REQUIRE(components >= 2048 + 256);
}
