// tests/ok-skinned-item-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;

// What a skinned item does with its numbers, before anything is drawn:
// the weights it keeps, the matrices a pose gives, and where the CPU
// reference puts each vertex. The GPU is held to the same answers in
// the next test file.

namespace {

  const float CLOSE   = 1e-4f;
  const float HALF_PI = 1.57079632679f;

  glm::quat identity() {
    return OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  }

  // A root at the origin and an arm one unit along +x.
  OkSkeleton rootAndArm() {
    OkSkeleton skeleton;
    skeleton.addBone("root", -1, glm::vec3(0.0f), identity());
    skeleton.addBone("arm", 0, glm::vec3(1.0f, 0.0f, 0.0f), identity());
    return skeleton;
  }

  // A square of four vertices around (cx, cy, 0), stride 5.
  std::vector<float> square(float cx, float cy, float half) {
    std::vector<float> v;
    float              xs[4] = {-half, half, half, -half};
    float              ys[4] = {-half, -half, half, half};
    for (int i = 0; i < 4; i++) {
      v.push_back(cx + xs[i]);
      v.push_back(cy + ys[i]);
      v.push_back(0.0f);
      v.push_back(0.0f);
      v.push_back(0.0f);
    }
    return v;
  }

  std::vector<unsigned int> squareFaces() {
    std::vector<unsigned int> faces;
    faces.push_back(0);
    faces.push_back(1);
    faces.push_back(2);
    faces.push_back(0);
    faces.push_back(2);
    faces.push_back(3);
    return faces;
  }

  // Four influences for each of `count` vertices, all the same.
  std::vector<float> repeat4(float a, float b, float c, float d, int count) {
    std::vector<float> out;
    for (int i = 0; i < count; i++) {
      out.push_back(a);
      out.push_back(b);
      out.push_back(c);
      out.push_back(d);
    }
    return out;
  }

  glm::vec3 averageOf(const std::vector<float> &xyz, size_t first,
                      size_t count) {
    glm::vec3 sum(0.0f);
    for (size_t i = first; i < first + count; i++) {
      sum += glm::vec3(xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]);
    }
    return sum / static_cast<float>(count);
  }

}  // namespace

TEST_CASE("An item hands back the vertices it stores", "[skinned]") {
  TestGLFWContext           context;
  OkItem                    item("plain");
  std::vector<float>        quad  = square(2.0f, 3.0f, 0.5f);
  std::vector<unsigned int> faces = squareFaces();
  item.addMesh(quad.data(), static_cast<long>(quad.size()), faces.data(),
               static_cast<long>(faces.size()), "");
  // Stored eight floats a vertex: position, texture coordinate, normal.
  REQUIRE(item.getVertexFloatCount() == 32);
  REQUIRE(item.getVertexData()[0] == 1.5f);
  REQUIRE(item.getVertexData()[9] == 2.5f);
}

TEST_CASE("A skinned item needs a skeleton before skinned geometry",
          "[skinned]") {
  TestGLFWContext           context;
  OkSkinnedItem             item("body");
  std::vector<float>        quad    = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces   = squareFaces();
  std::vector<float>        joints  = repeat4(1, 0, 0, 0, 4);
  std::vector<float>        weights = repeat4(1, 0, 0, 0, 4);
  REQUIRE_FALSE(item.addSkinnedMesh(
      quad.data(), static_cast<long>(quad.size()), faces.data(),
      static_cast<long>(faces.size()), "", 5, joints.data(), weights.data()));
  REQUIRE(item.getVertexCount() == 0);
}

TEST_CASE("Weights are normalised and kept in step with the vertices",
          "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad  = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces = squareFaces();
  // A rigid piece first, then a skinned one: the rigid vertices get no
  // weights, and the skinned ones' line up after them.
  item.addMesh(quad.data(), static_cast<long>(quad.size()), faces.data(),
               static_cast<long>(faces.size()), "");
  std::vector<float> joints  = repeat4(0, 1, 0, 0, 4);
  std::vector<float> weights = repeat4(2, 2, 0, 0, 4);
  REQUIRE(item.addSkinnedMesh(quad.data(), static_cast<long>(quad.size()),
                              faces.data(), static_cast<long>(faces.size()), "",
                              5, joints.data(), weights.data()));
  REQUIRE(item.getVertexCount() == 8);
  REQUIRE(item.getWeights().size() == 32);
  REQUIRE(item.getWeights()[0] == 0.0f);
  REQUIRE_THAT(item.getWeights()[16], WithinAbs(0.5f, CLOSE));
  REQUIRE_THAT(item.getWeights()[17], WithinAbs(0.5f, CLOSE));
  REQUIRE(item.getJoints()[17] == 1.0f);
}

TEST_CASE("A joint outside the skeleton is refused", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad    = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces   = squareFaces();
  std::vector<float>        joints  = repeat4(5, 0, 0, 0, 4);
  std::vector<float>        weights = repeat4(1, 0, 0, 0, 4);
  REQUIRE_FALSE(item.addSkinnedMesh(
      quad.data(), static_cast<long>(quad.size()), faces.data(),
      static_cast<long>(faces.size()), "", 5, joints.data(), weights.data()));
  REQUIRE(item.getVertexCount() == 0);
}

TEST_CASE("At rest every skin matrix is the identity", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  REQUIRE(item.getSkinMatrices().size() == 2);
  for (size_t b = 0; b < 2; b++) {
    for (int c = 0; c < 4; c++) {
      for (int r = 0; r < 4; r++) {
        float expected = c == r ? 1.0f : 0.0f;
        REQUIRE_THAT(item.getSkinMatrices()[b][c][r],
                     WithinAbs(expected, CLOSE));
      }
    }
  }
}

TEST_CASE("Posing moves vertices with their bones", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad    = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces   = squareFaces();
  std::vector<float>        joints  = repeat4(1, 0, 0, 0, 4);
  std::vector<float>        weights = repeat4(1, 0, 0, 0, 4);
  REQUIRE(item.addSkinnedMesh(quad.data(), static_cast<long>(quad.size()),
                              faces.data(), static_cast<long>(faces.size()), "",
                              5, joints.data(), weights.data()));
  // A vertex at (2, 0, 0), half on the root and half on the arm.
  std::vector<float> tip    = square(2.0f, 0.0f, 0.0f);
  std::vector<float> split  = repeat4(0, 1, 0, 0, 4);
  std::vector<float> halves = repeat4(0.5f, 0.5f, 0, 0, 4);
  REQUIRE(item.addSkinnedMesh(tip.data(), static_cast<long>(tip.size()),
                              faces.data(), static_cast<long>(faces.size()), "",
                              5, split.data(), halves.data()));

  OkPose pose       = item.getSkeleton().restPose();
  pose.rotations[1] = glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(item.setPose(pose));
  std::vector<float> moved;
  item.skinPositions(&moved);
  REQUIRE(moved.size() == 24);
  // The square turns about the arm's own origin, (1, 0, 0): it stays.
  glm::vec3 centre = averageOf(moved, 0, 4);
  REQUIRE_THAT(centre.x, WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(centre.y, WithinAbs(0.0f, CLOSE));
  // The arm alone would take (2, 0, 0) to (1, 1, 0); the root keeps it
  // at (2, 0, 0); half of each is (1.5, 0.5, 0).
  glm::vec3 blended = averageOf(moved, 4, 4);
  REQUIRE_THAT(blended.x, WithinAbs(1.5f, CLOSE));
  REQUIRE_THAT(blended.y, WithinAbs(0.5f, CLOSE));
}

TEST_CASE("Turning the root carries the arm round", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad    = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces   = squareFaces();
  std::vector<float>        joints  = repeat4(1, 0, 0, 0, 4);
  std::vector<float>        weights = repeat4(1, 0, 0, 0, 4);
  REQUIRE(item.addSkinnedMesh(quad.data(), static_cast<long>(quad.size()),
                              faces.data(), static_cast<long>(faces.size()), "",
                              5, joints.data(), weights.data()));
  OkPose pose       = item.getSkeleton().restPose();
  pose.rotations[0] = glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(item.setPose(pose));
  std::vector<float> moved;
  item.skinPositions(&moved);
  glm::vec3 centre = averageOf(moved, 0, 4);
  REQUIRE_THAT(centre.x, WithinAbs(0.0f, CLOSE));
  REQUIRE_THAT(centre.y, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("Unweighted vertices stay where they are", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad  = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces = squareFaces();
  item.addMesh(quad.data(), static_cast<long>(quad.size()), faces.data(),
               static_cast<long>(faces.size()), "");
  OkPose pose       = item.getSkeleton().restPose();
  pose.rotations[0] = glm::angleAxis(HALF_PI, glm::vec3(0.0f, 0.0f, 1.0f));
  REQUIRE(item.setPose(pose));
  std::vector<float> moved;
  item.skinPositions(&moved);
  REQUIRE_THAT(averageOf(moved, 0, 4).x, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("A pose or bind list of the wrong size is refused", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  OkPose pose = item.getSkeleton().restPose();
  pose.rotations.pop_back();
  REQUIRE_FALSE(item.setPose(pose));
  std::vector<glm::mat4> one(1, glm::mat4(1.0f));
  REQUIRE_FALSE(item.setInverseBindMatrices(one));
}

TEST_CASE("Given inverse bind matrices replace the rest pose's", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  // Identity binds: the mesh was modelled with every bone at the origin,
  // so at rest a vertex bound to the arm is carried to the arm.
  std::vector<glm::mat4> binds(2, glm::mat4(1.0f));
  REQUIRE(item.setInverseBindMatrices(binds));
  glm::vec3 point(0.0f);
  float     joints[4]  = {1.0f, 0.0f, 0.0f, 0.0f};
  float     weights[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 moved =
      OkSkinnedItem::skinPoint(point, joints, weights, item.getSkinMatrices());
  REQUIRE_THAT(moved.x, WithinAbs(1.0f, CLOSE));
}

TEST_CASE("A joint out of range is clamped like the shader clamps it",
          "[skinned]") {
  // No item: the CPU skinning is pure arithmetic on the matrices given.
  std::vector<glm::mat4> matrices;
  matrices.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(1, 0, 0)));
  matrices.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 0)));
  glm::vec3 point(0.0f);
  float     weights[4] = {1.0f, 0.0f, 0.0f, 0.0f};

  SECTION("past the last bone: the last one") {
    float     joints[4] = {7.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 moved =
        OkSkinnedItem::skinPoint(point, joints, weights, matrices);
    REQUIRE_THAT(moved.y, WithinAbs(2.0f, CLOSE));
  }
  SECTION("below the first: the first one") {
    float     joints[4] = {-3.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 moved =
        OkSkinnedItem::skinPoint(point, joints, weights, matrices);
    REQUIRE_THAT(moved.x, WithinAbs(1.0f, CLOSE));
  }
  SECTION("no matrices at all: the point as it is") {
    float     joints[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 moved     = OkSkinnedItem::skinPoint(point, joints, weights,
                                                   std::vector<glm::mat4>());
    REQUIRE_THAT(moved.x, WithinAbs(0.0f, CLOSE));
  }
}

TEST_CASE("A skeleton with more bones than the shader holds is refused",
          "[skinned]") {
  TestGLFWContext context;
  OkSkeleton      chain;
  chain.addBone("b0", -1, glm::vec3(0.0f), identity());
  for (int i = 1; i <= OkSkinnedItem::MAX_BONES; i++) {
    chain.addBone("b" + std::to_string(i), i - 1, glm::vec3(0.1f, 0, 0),
                  identity());
  }
  OkSkinnedItem item("too-many");
  REQUIRE_FALSE(item.setSkeleton(chain));
}

TEST_CASE("A new skeleton must still hold every weighted joint", "[skinned]") {
  TestGLFWContext context;
  OkSkinnedItem   item("body");
  REQUIRE(item.setSkeleton(rootAndArm()));
  std::vector<float>        quad    = square(1.0f, 0.0f, 0.1f);
  std::vector<unsigned int> faces   = squareFaces();
  std::vector<float>        joints  = repeat4(1, 0, 0, 0, 4);
  std::vector<float>        weights = repeat4(1, 0, 0, 0, 4);
  REQUIRE(item.addSkinnedMesh(quad.data(), static_cast<long>(quad.size()),
                              faces.data(), static_cast<long>(faces.size()), "",
                              5, joints.data(), weights.data()));
  // One bone: the vertices on the arm would point past the matrices.
  OkSkeleton alone;
  alone.addBone("root", -1, glm::vec3(0.0f), identity());
  REQUIRE_FALSE(item.setSkeleton(alone));
  REQUIRE(item.getSkeleton().getBoneCount() == 2);
  REQUIRE(item.getSkinMatrices().size() == 2);
  // Three bones still hold joint 1.
  OkSkeleton more = rootAndArm();
  more.addBone("hand", 1, glm::vec3(0.5f, 0.0f, 0.0f), identity());
  REQUIRE(item.setSkeleton(more));
  REQUIRE(item.getSkeleton().getBoneCount() == 3);
}
