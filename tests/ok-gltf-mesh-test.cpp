// tests/ok-gltf-mesh-test.cpp
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/skinned_item.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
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
