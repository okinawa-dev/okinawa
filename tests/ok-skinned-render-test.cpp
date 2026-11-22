// tests/ok-skinned-render-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/config/config.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "okinawa/render/render_target.hpp"
#include "okinawa/shaders/shaders.hpp"
#include "okinawa/utils/assets.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

// The GPU against the CPU: the pixel the CPU reference says a skinned
// square lands on is the one the world shader paints.

namespace {

  const int   SIDE    = 16;
  const float HALF_PI = 1.57079632679f;

  glm::quat identity() {
    return OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  }

  /** @brief The world program, an unlit orthographic view of -1..1. */
  class Stage {
  public:
    Stage() {
      program = OkShader::createProgram(
          OkAssets::loadShaderSource("world.vert.glsl"),
          OkAssets::loadShaderSource("world.frag.glsl"));
      target.resize(SIDE, SIDE);
    }
    ~Stage() {
      if (program != 0) {
        glDeleteProgram(program);
      }
    }

    void begin() {
      target.bind();
      glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
      glDepthMask(GL_TRUE);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      glEnable(GL_DEPTH_TEST);
      glDepthFunc(GL_LESS);
      glDisable(GL_BLEND);
      glDisable(GL_CULL_FACE);
      glUseProgram(program);
      OkConfig::setBool("graphics.wireframe", false);
      OkConfig::setBool("graphics.textures", true);
      glm::mat4 view = glm::mat4(1.0f);
      glm::mat4 proj = glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 10.0f);
      glUniformMatrix4fv(glGetUniformLocation(program, "view"), 1, GL_FALSE,
                         glm::value_ptr(view));
      OkItem::setPassView(glm::value_ptr(view));
      glUniformMatrix4fv(glGetUniformLocation(program, "projection"), 1,
                         GL_FALSE, glm::value_ptr(proj));
      glUniform1f(glGetUniformLocation(program, "lightingOn"), 0.0f);
      glUniform3f(glGetUniformLocation(program, "sceneTint"), 1.0f, 1.0f, 1.0f);
      glUniform1f(glGetUniformLocation(program, "fogDensity"), 0.0f);
      glUniform1f(glGetUniformLocation(program, "shadowStrength"), 0.0f);
      glUniform1i(glGetUniformLocation(program, "shadowCascades"), 0);
      glUniform1f(glGetUniformLocation(program, "pointLightLevel"), 0.0f);
      glUniform1i(glGetUniformLocation(program, "pointLightCount"), 0);
      glUniform1f(glGetUniformLocation(program, "clusteredOn"), 0.0f);
      glUniform1f(glGetUniformLocation(program, "itemFade"), 1.0f);
      glUniform1i(glGetUniformLocation(program, "texture0"), 0);
      glUniform1i(glGetUniformLocation(program, "tintMask"), 1);
      glUniform1i(glGetUniformLocation(program, "shadowMap"), 3);
      glUniform1i(glGetUniformLocation(program, "clusterLights"), 4);
      glUniform1i(glGetUniformLocation(program, "clusterIndices"), 5);
      glUniform1i(glGetUniformLocation(program, "clusterGrid"), 6);
    }

    // The pixel under a point of the view, read while the target is bound.
    std::array<float, 4> pixelAt(float x, float y) {
      int px = static_cast<int>(std::floor((x + 1.0f) * 0.5f * SIDE));
      int py = static_cast<int>(std::floor((y + 1.0f) * 0.5f * SIDE));
      std::array<float, 4> out = {0.0f, 0.0f, 0.0f, 0.0f};
      glReadPixels(px, py, 1, 1, GL_RGBA, GL_FLOAT, out.data());
      return out;
    }

    void end() {
      target.unbind();
    }

    GLuint         program;
    OkRenderTarget target;
  };

  // A red square around (0.5, 0, -1), all on the arm bone, which stands
  // at (0.5, 0, 0) on a root at the origin.
  OkSkinnedItem *redArm() {
    OkSkeleton skeleton;
    skeleton.addBone("root", -1, glm::vec3(0.0f), identity());
    skeleton.addBone("arm", 0, glm::vec3(0.5f, 0.0f, 0.0f), identity());
    OkSkinnedItem *item = new OkSkinnedItem("arm");
    item->setSkeleton(skeleton);
    std::array<float, 20> quad = {
        0.35f, -0.15f, -1.0f, 0.0f, 0.0f,  //
        0.65f, -0.15f, -1.0f, 1.0f, 0.0f,  //
        0.65f, 0.15f,  -1.0f, 1.0f, 1.0f,  //
        0.35f, 0.15f,  -1.0f, 0.0f, 1.0f,  //
    };
    std::array<unsigned int, 6> faces   = {0, 1, 2, 0, 2, 3};
    std::array<float, 16>       joints  = {1, 0, 0, 0, 1, 0, 0, 0,
                                           1, 0, 0, 0, 1, 0, 0, 0};
    std::array<float, 16>       weights = {1, 0, 0, 0, 1, 0, 0, 0,
                                           1, 0, 0, 0, 1, 0, 0, 0};
    item->addSkinnedMesh(quad.data(), static_cast<long>(quad.size()),
                         faces.data(), static_cast<long>(faces.size()), "", 5,
                         joints.data(), weights.data());
    item->upload();
    item->setFillColor(1.0f, 0.0f, 0.0f);
    item->updateTransform();
    return item;
  }

  glm::vec3 cpuCentre(const OkSkinnedItem &item) {
    std::vector<float> xyz;
    item.skinPositions(&xyz);
    glm::vec3 sum(0.0f);
    for (size_t v = 0; v < 4; v++) {
      sum += glm::vec3(xyz[v * 3], xyz[v * 3 + 1], xyz[v * 3 + 2]);
    }
    return sum * 0.25f;
  }

}  // namespace

TEST_CASE("At rest a skinned item draws its mesh where it was modelled",
          "[skinned-gpu]") {
  TestGLFWContext context;
  Stage           stage;
  OkSkinnedItem  *item = redArm();
  stage.begin();
  item->draw();
  REQUIRE(stage.pixelAt(0.5f, 0.0f)[0] > 0.9f);
  REQUIRE(stage.pixelAt(0.0f, 0.5f)[0] < 0.1f);
  stage.end();
  delete item;
}

TEST_CASE("The GPU puts a skinned vertex where the CPU says", "[skinned-gpu]") {
  TestGLFWContext context;
  Stage           stage;
  OkSkinnedItem  *item = redArm();
  OkPose          pose = item->getSkeleton().restPose();
  pose.rotations[0]    = glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(item->setPose(pose));
  glm::vec3 expected = cpuCentre(*item);
  REQUIRE(std::fabs(expected.x) < 1e-4f);
  REQUIRE(std::fabs(expected.y - 0.5f) < 1e-4f);

  stage.begin();
  item->draw();
  // Painted where the CPU put it, and gone from where it was.
  REQUIRE(stage.pixelAt(expected.x, expected.y)[0] > 0.9f);
  REQUIRE(stage.pixelAt(0.5f, 0.0f)[0] < 0.1f);
  stage.end();
  delete item;
}

TEST_CASE("An ordinary item drawn after a skinned one is not bent",
          "[skinned-gpu]") {
  TestGLFWContext context;
  Stage           stage;
  OkSkinnedItem  *arm  = redArm();
  OkPose          pose = arm->getSkeleton().restPose();
  pose.rotations[0]    = glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  arm->setPose(pose);

  std::array<float, 20> quad = {
      -0.65f, -0.65f, -1.0f, 0.0f, 0.0f,  //
      -0.35f, -0.65f, -1.0f, 1.0f, 0.0f,  //
      -0.35f, -0.35f, -1.0f, 1.0f, 1.0f,  //
      -0.65f, -0.35f, -1.0f, 0.0f, 1.0f,  //
  };
  std::array<unsigned int, 6> faces = {0, 1, 2, 0, 2, 3};
  OkItem plain("plain", quad.data(), static_cast<long>(quad.size()),
               faces.data(), static_cast<long>(faces.size()));
  plain.setFillColor(0.0f, 1.0f, 0.0f);
  plain.updateTransform();

  stage.begin();
  arm->draw();
  plain.draw();
  REQUIRE(stage.pixelAt(-0.5f, -0.5f)[1] > 0.9f);
  stage.end();
  delete arm;
}
