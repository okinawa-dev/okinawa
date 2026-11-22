// tests/ok-gltf-texture-test.cpp
#include "okinawa/handlers/textures.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/material.hpp"
#include "okinawa/mcp/mcp-image.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

  bool textureLoaded(const std::string &name) {
    std::vector<std::string> names =
        OkTextureHandler::getInstance()->getTextureNames();
    for (size_t i = 0; i < names.size(); i++) {
      if (names[i] == name) {
        return true;
      }
    }
    return false;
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

  std::vector<unsigned char> tinyPng() {
    std::vector<unsigned char> rgba = {255, 0, 0,   255, 0,   255, 0,   255,
                                       0,   0, 255, 255, 255, 255, 255, 255};
    std::vector<unsigned char> png;
    OkMcpImage::encodePng(rgba, 2, 2, png);
    return png;
  }

  // One textured triangle wearing texture 0 of the document.
  void addTexturedTriangle(TestGltf *g, int texture) {
    std::vector<float> pos = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::vector<float> uv  = {0, 0, 1, 0, 0, 1};
    int                p   = g->addFloats(pos, "VEC3", 3);
    int                t   = g->addFloats(uv, "VEC2", 2);
    nlohmann::json     material;
    material["pbrMetallicRoughness"]["baseColorTexture"]["index"] = texture;
    g->addMaterial(material);
    nlohmann::json primitive;
    primitive["attributes"]["POSITION"]   = p;
    primitive["attributes"]["TEXCOORD_0"] = t;
    primitive["material"]                 = 0;
    nlohmann::json mesh;
    mesh["primitives"] = nlohmann::json::array({primitive});
    g->addMesh(mesh);
    nlohmann::json node;
    node["mesh"] = 0;
    g->addNode(node, -1);
  }

}  // namespace

TEST_CASE("A .glb's embedded image becomes the range's texture",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-embedded");
  std::string     path = dir + "/atlas.glb";
  TestGltf        g;
  addTexturedTriangle(&g, g.addImageInBuffer(tinyPng()));
  REQUIRE(g.writeGlb(path));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(textureLoaded(path + "#image0"));
  // The item holds the only reference: gone with it.
  delete result.item;
  REQUIRE_FALSE(textureLoaded(path + "#image0"));
  testRemoveDir(dir);
}

TEST_CASE("A .gltf's image file beside it is loaded, its URI decoded",
          "[gltf-texture]") {
  TestGLFWContext            context;
  std::string                dir = testFreshDir("gltf-external");
  std::vector<unsigned char> png = tinyPng();
  std::string   image = (std::filesystem::path(dir) / "skin tex.png").string();
  std::ofstream file(image.c_str(), std::ios::binary);
  file.write(reinterpret_cast<const char *>(png.data()),
             static_cast<std::streamsize>(png.size()));
  file.close();
  TestGltf g;
  addTexturedTriangle(&g, g.addImageUri("skin%20tex.png"));
  std::string path = dir + "/prop.gltf";
  REQUIRE(g.writeGltf(path));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.unsupported.empty());
  REQUIRE(textureLoaded(image));
  delete result.item;
  REQUIRE_FALSE(textureLoaded(image));
  testRemoveDir(dir);
}

TEST_CASE("A missing image or a data URI image is listed, not fatal",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-no-image");

  SECTION("missing file") {
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri("nowhere.png"));
    REQUIRE(g.writeGltf(dir + "/a.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/a.gltf", &result));
    REQUIRE(mentions(result.unsupported, "nowhere.png"));
    delete result.item;
  }
  SECTION("data URI") {
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri("data:image/png;base64,AAAA"));
    REQUIRE(g.writeGltf(dir + "/b.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/b.gltf", &result));
    REQUIRE(mentions(result.unsupported, "data URI"));
    delete result.item;
  }
  testRemoveDir(dir);
}

TEST_CASE("Alpha modes become cutout and blended materials", "[gltf-texture]") {
  TestGLFWContext    context;
  std::string        dir = testFreshDir("gltf-alpha");
  TestGltf           g;
  std::vector<float> pos = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  int                p   = g.addFloats(pos, "VEC3", 3);
  nlohmann::json     mask;
  mask["alphaMode"] = "MASK";
  g.addMaterial(mask);
  nlohmann::json blend;
  blend["alphaMode"] = "BLEND";
  g.addMaterial(blend);
  nlohmann::json first;
  first["attributes"]["POSITION"] = p;
  first["material"]               = 0;
  nlohmann::json second;
  second["attributes"]["POSITION"] = p;
  second["material"]               = 1;
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({first, second});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  REQUIRE(g.writeGlb(dir + "/alpha.glb"));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/alpha.glb", &result));
  REQUIRE(result.item->getRangeMaterial(0)->blend == OK_BLEND_CUTOUT);
  REQUIRE(result.item->getRangeMaterial(1)->blend == OK_BLEND_ALPHA);
  delete result.item;
  testRemoveDir(dir);
}
