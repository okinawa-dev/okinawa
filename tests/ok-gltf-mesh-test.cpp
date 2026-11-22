// tests/ok-gltf-mesh-test.cpp
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  const float CLOSE = 1e-5f;

  // One mesh of two triangles in a node moved to (1, 2, 3) and scaled 2.
  // The first has normals, texture coordinates, indices and a material
  // whose linear grey 0.214 is sRGB 0.5; the second has positions only.
  TestGltf twoTriangles() {
    TestGltf           g;
    std::vector<float> posA = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::vector<float> norA = {0, 0, 1, 0, 0, 1, 0, 0, 1};
    std::vector<float> uvA  = {0.25f, 0, 1, 0, 0, 1};
    std::vector<float> posB = {0, 0, 1, 1, 0, 1, 0, 1, 1};
    int                a    = g.addFloats(posA, "VEC3", 3);
    int                n    = g.addFloats(norA, "VEC3", 3);
    int                uv   = g.addFloats(uvA, "VEC2", 2);
    int                idx  = g.addIndices({0, 1, 2});
    int                b    = g.addFloats(posB, "VEC3", 3);

    nlohmann::json material;
    material["pbrMetallicRoughness"]["baseColorFactor"] =
        nlohmann::json::array({0.214f, 0.214f, 0.214f, 1.0f});
    g.addMaterial(material);

    nlohmann::json first;
    first["attributes"]["POSITION"]   = a;
    first["attributes"]["NORMAL"]     = n;
    first["attributes"]["TEXCOORD_0"] = uv;
    first["indices"]                  = idx;
    first["material"]                 = 0;
    nlohmann::json second;
    second["attributes"]["POSITION"] = b;
    nlohmann::json mesh;
    mesh["name"]       = "tris";
    mesh["primitives"] = nlohmann::json::array({first, second});
    g.addMesh(mesh);

    nlohmann::json node;
    node["name"]        = "placed";
    node["mesh"]        = 0;
    node["translation"] = testVec3(1, 2, 3);
    node["scale"]       = testVec3(2, 2, 2);
    g.addNode(node, -1);
    return g;
  }

  void checkTwoTriangles(const OkGltfImporter::Result &result) {
    REQUIRE(result.error.empty());
    REQUIRE(result.item != nullptr);
    REQUIRE_FALSE(result.skinned);
    REQUIRE(dynamic_cast<OkSkinnedItem *>(result.item) == nullptr);
    REQUIRE(result.primitiveCount == 2);
    REQUIRE(result.item->getName() == "tris");
    REQUIRE(result.item->getMaterialCount() == 2);
    REQUIRE(result.item->getIndexCount() == 6);
    REQUIRE(result.item->getVertexFloatCount() == 48);
    const float *v = result.item->getVertexData();
    // The node's transform is baked into the vertices.
    REQUIRE_THAT(v[0], WithinAbs(1.0f, CLOSE));
    REQUIRE_THAT(v[1], WithinAbs(2.0f, CLOSE));
    REQUIRE_THAT(v[8], WithinAbs(3.0f, CLOSE));
    REQUIRE_THAT(v[26], WithinAbs(5.0f, CLOSE));
    // glTF counts v from the top of the image, the engine from the bottom.
    REQUIRE_THAT(v[3], WithinAbs(0.25f, CLOSE));
    REQUIRE_THAT(v[4], WithinAbs(1.0f, CLOSE));
    REQUIRE_THAT(v[7], WithinAbs(1.0f, CLOSE));
    // Linear 0.214 comes in as the engine's sRGB 0.5; no material is white.
    REQUIRE_THAT(result.item->getRangeMaterial(0)->tint[0],
                 WithinAbs(0.5f, 0.002f));
    REQUIRE(result.item->getRangeMaterial(0)->tint[3] == 1.0f);
    REQUIRE(result.item->getRangeMaterial(1)->tint[0] == 1.0f);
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

  // A square in the XY plane facing +Z: corners (0,0) (1,0) (1,1) (0,1),
  // normals (0, 0, 1). One primitive drawn with `mode` from `indices`
  // (-1: none), in one node with `node`'s transform.
  TestGltf oneSquare(int mode, int indices, TestGltf g, nlohmann::json node) {
    std::vector<float> pos = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    std::vector<float> nor = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    nlohmann::json     primitive;
    primitive["attributes"]["POSITION"] = g.addFloats(pos, "VEC3", 3);
    primitive["attributes"]["NORMAL"]   = g.addFloats(nor, "VEC3", 3);
    primitive["mode"]                   = mode;
    if (indices >= 0) {
      primitive["indices"] = indices;
    }
    nlohmann::json mesh;
    mesh["name"]       = "square";
    mesh["primitives"] = nlohmann::json::array({primitive});
    g.addMesh(mesh);
    node["mesh"] = 0;
    g.addNode(node, -1);
    return g;
  }

  /** @brief Write a document as .glb in `dir` and import it. */
  bool importGlb(const TestGltf &g, const std::string &dir,
                 OkGltfImporter::Result *result) {
    std::string path = dir + "/model.glb";
    REQUIRE(g.writeGlb(path));
    return OkGltfImporter::importFile(path, result);
  }

  glm::vec3 vertexOf(const OkItem *item, unsigned int v) {
    const float *data = item->getVertexData() + v * 8;
    return glm::vec3(data[0], data[1], data[2]);
  }

  glm::vec3 normalOf(const OkItem *item, unsigned int v) {
    const float *data = item->getVertexData() + v * 8;
    return glm::vec3(data[5], data[6], data[7]);
  }

  // Every triangle is wound counter-clockwise seen from where its
  // normals point: the side the engine's back-face culling keeps.
  void requireFrontFacing(const OkItem *item) {
    const unsigned int *index = item->getIndexData();
    REQUIRE(index != nullptr);
    for (long t = 0; t + 2 < item->getIndexCount(); t += 3) {
      glm::vec3 a    = vertexOf(item, index[t]);
      glm::vec3 b    = vertexOf(item, index[t + 1]);
      glm::vec3 c    = vertexOf(item, index[t + 2]);
      glm::vec3 face = glm::cross(b - a, c - a);
      REQUIRE(glm::dot(face, normalOf(item, index[t])) > 0.0f);
    }
  }

}  // namespace

TEST_CASE("A .gltf and its .bin import as one item, a range per primitive",
          "[gltf]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-mesh");
  std::string     path = dir + "/tris.gltf";
  REQUIRE(twoTriangles().writeGltf(path));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  checkTwoTriangles(result);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("The same document as a .glb imports the same", "[gltf]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("glb-mesh");
  std::string     path = dir + "/tris.glb";
  REQUIRE(twoTriangles().writeGlb(path));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  checkTwoTriangles(result);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Linear colour is turned into the engine's sRGB", "[gltf]") {
  REQUIRE(OkGltfImporter::linearToSrgb(0.0f) == 0.0f);
  REQUIRE_THAT(OkGltfImporter::linearToSrgb(1.0f), WithinAbs(1.0f, CLOSE));
  REQUIRE_THAT(OkGltfImporter::linearToSrgb(0.214f), WithinAbs(0.5f, 0.001f));
  REQUIRE_THAT(OkGltfImporter::linearToSrgb(0.0031308f),
               WithinAbs(0.04045f, 0.0001f));
  REQUIRE(OkGltfImporter::linearToSrgb(2.0f) == 1.0f);
}

TEST_CASE("A file that is not there is an error naming it", "[gltf]") {
  OkGltfImporter::Result result;
  REQUIRE_FALSE(OkGltfImporter::importFile("/nowhere/at/all.glb", &result));
  REQUIRE(result.item == nullptr);
  REQUIRE(result.error.find("/nowhere/at/all.glb") != std::string::npos);
}

TEST_CASE("The item takes the file's name, not its mesh's", "[gltf]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-name");
  std::string     path = dir + "/model.gltf";
  REQUIRE(twoTriangles().writeGltf(path));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.item->getName() == "model");
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("16-bit and 8-bit indices are read like 32-bit ones", "[gltf]") {
  TestGLFWContext context;
  std::string     dir   = testFreshDir("gltf-index-sizes");
  bool            bytes = GENERATE(false, true);
  TestGltf        g;
  int             indices = -1;
  if (bytes) {
    indices = g.addIndices8({0, 1, 2, 0, 2, 3});
  } else {
    indices = g.addIndices16({0, 1, 2, 0, 2, 3});
  }
  OkGltfImporter::Result result;
  REQUIRE(importGlb(oneSquare(4, indices, g, nlohmann::json::object()), dir,
                    &result));
  REQUIRE(result.item->getIndexCount() == 6);
  const unsigned int *index = result.item->getIndexData();
  REQUIRE(index[4] == 2);
  REQUIRE(index[5] == 3);
  requireFrontFacing(result.item);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A mirrored node keeps its triangles facing out", "[gltf]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-mirror");
  TestGltf        g;
  int             indices = g.addIndices({0, 1, 2, 0, 2, 3});
  nlohmann::json  node;
  node["scale"] = testVec3(-1, 1, 1);
  OkGltfImporter::Result result;
  REQUIRE(importGlb(oneSquare(4, indices, g, node), dir, &result));
  // Mirrored in X, the square still faces +Z, and so do its triangles.
  REQUIRE_THAT(vertexOf(result.item, 1).x, WithinAbs(-1.0f, CLOSE));
  REQUIRE_THAT(normalOf(result.item, 0).z, WithinAbs(1.0f, CLOSE));
  requireFrontFacing(result.item);
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A node scaled to nothing still gets unit normals", "[gltf]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-flat");
  TestGltf        g;
  int             indices = g.addIndices({0, 1, 2, 0, 2, 3});
  nlohmann::json  node;
  // Flattened along Z, the very axis the normals point along.
  node["scale"] = testVec3(1, 1, 0);
  OkGltfImporter::Result result;
  REQUIRE(importGlb(oneSquare(4, indices, g, node), dir, &result));
  for (unsigned int v = 0; v < 4; v++) {
    glm::vec3 n = normalOf(result.item, v);
    REQUIRE(std::isfinite(n.x));
    REQUIRE(std::isfinite(n.y));
    REQUIRE(std::isfinite(n.z));
    REQUIRE_THAT(glm::length(n), WithinAbs(1.0f, CLOSE));
  }
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Triangle strips and fans become triangle lists", "[gltf]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-strip-fan");
  OkGltfImporter::Result result;

  SECTION("strip") {
    // Corners 0 1 3 2: triangles (0 1 3) and, turned back, (1 2 3).
    TestGltf g;
    int      indices = g.addIndices({0, 1, 3, 2});
    REQUIRE(importGlb(oneSquare(5, indices, g, nlohmann::json::object()), dir,
                      &result));
    REQUIRE(result.item->getIndexCount() == 6);
    const unsigned int *index = result.item->getIndexData();
    REQUIRE(index[3] == 1);
    REQUIRE(index[4] == 2);
    REQUIRE(index[5] == 3);
    requireFrontFacing(result.item);
  }
  SECTION("fan") {
    // No indices: corners 0 1 2 3 make (0 1 2) and (0 2 3).
    REQUIRE(importGlb(oneSquare(6, -1, TestGltf(), nlohmann::json::object()),
                      dir, &result));
    REQUIRE(result.item->getIndexCount() == 6);
    const unsigned int *index = result.item->getIndexData();
    REQUIRE(index[3] == 0);
    REQUIRE(index[4] == 2);
    REQUIRE(index[5] == 3);
    requireFrontFacing(result.item);
  }
  REQUIRE(result.unsupported.empty());
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Points and lines are listed and skipped", "[gltf]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-points");
  TestGltf        g   = oneSquare(4, -1, TestGltf(), nlohmann::json::object());
  nlohmann::json  points = g.doc["meshes"][0]["primitives"][0];
  points["mode"]         = 0;
  g.doc["meshes"][0]["primitives"].push_back(points);
  OkGltfImporter::Result result;
  REQUIRE(importGlb(g, dir, &result));
  REQUIRE(result.primitiveCount == 1);
  REQUIRE(mentions(result.unsupported, "points and lines"));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("An index count that is not whole triangles is listed", "[gltf]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-leftover");
  TestGltf               g;
  int                    indices = g.addIndices({0, 1, 2, 3});
  OkGltfImporter::Result result;
  REQUIRE(importGlb(oneSquare(4, indices, g, nlohmann::json::object()), dir,
                    &result));
  REQUIRE(result.item->getIndexCount() == 3);
  REQUIRE(mentions(result.unsupported, "not a multiple of three"));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Sparse indices and indices without data are refused", "[gltf]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-bad-indices");
  TestGltf        g;
  int             good    = g.addIndices({0, 1, 2});
  int             indices = g.addIndices({0, 1, 2});
  SECTION("sparse") {
    // Corner 2 replaced by 3 through a sparse substitution.
    std::vector<unsigned int> where = {2};
    std::vector<unsigned int> value = {3};
    nlohmann::json            sparse;
    sparse["count"]                    = 1;
    sparse["indices"]["bufferView"]    = g.addView(where.data(), 4);
    sparse["indices"]["componentType"] = 5125;
    sparse["values"]["bufferView"]     = g.addView(value.data(), 4);
    g.doc["accessors"][static_cast<size_t>(indices)]["sparse"] = sparse;
  }
  SECTION("no data") {
    g.doc["accessors"][static_cast<size_t>(indices)].erase("bufferView");
  }
  // A second, good primitive so the file still imports.
  TestGltf       doc   = oneSquare(4, indices, g, nlohmann::json::object());
  nlohmann::json other = doc.doc["meshes"][0]["primitives"][0];
  other["indices"]     = good;
  doc.doc["meshes"][0]["primitives"].push_back(other);
  OkGltfImporter::Result result;
  REQUIRE(importGlb(doc, dir, &result));
  REQUIRE(result.primitiveCount == 1);
  REQUIRE((mentions(result.unsupported, "sparse index data") ||
           mentions(result.unsupported, "indices have no data")));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A .gltf whose .bin is missing is an error naming both", "[gltf]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-no-bin");
  std::string     path = dir + "/tris.gltf";
  REQUIRE(twoTriangles().writeGltf(path));
  std::filesystem::remove(dir + "/tris.bin");
  OkGltfImporter::Result result;
  REQUIRE_FALSE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.item == nullptr);
  REQUIRE(result.error.find(path) != std::string::npos);
  REQUIRE(result.error.find("tris.bin") != std::string::npos);
  testRemoveDir(dir);
}

TEST_CASE("A test document with no binary data writes no buffer", "[gltf]") {
  std::string dir = testFreshDir("gltf-empty-bin");
  TestGltf    g;
  REQUIRE(g.writeGltf(dir + "/empty.gltf"));
  REQUIRE_FALSE(std::filesystem::exists(dir + "/empty.bin"));
  std::ifstream  text((dir + "/empty.gltf").c_str());
  nlohmann::json written = nlohmann::json::parse(text);
  REQUIRE_FALSE(written.contains("buffers"));
  REQUIRE(g.writeGlb(dir + "/empty.glb"));
  // Header and JSON chunk only.
  REQUIRE(std::filesystem::file_size(dir + "/empty.glb") ==
          12 + 8 + written.dump().size() + (4 - written.dump().size() % 4) % 4);
  // Two calls with one name never share a directory.
  std::string again = testFreshDir("gltf-empty-bin");
  REQUIRE(again != dir);
  testRemoveDir(again);
  testRemoveDir(dir);
}
