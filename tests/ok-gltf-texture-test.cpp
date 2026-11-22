// tests/ok-gltf-texture-test.cpp
#include "okinawa/handlers/textures.hpp"
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/item/material.hpp"
#include "okinawa/item/texture.hpp"
#include "okinawa/mcp/mcp-image.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <chrono>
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

  /**
   * @brief The texture loaded for a file: the importer names it by the
   *        file's canonical path and a stamp of its contents. Empty when
   *        none is loaded.
   */
  std::string loadedFor(const std::string &file, const std::string &part) {
    std::string prefix =
        std::filesystem::weakly_canonical(std::filesystem::path(file))
            .string() +
        part;
    std::vector<std::string> names =
        OkTextureHandler::getInstance()->getTextureNames();
    for (size_t i = 0; i < names.size(); i++) {
      if (names[i].compare(0, prefix.size(), prefix) == 0) {
        return names[i];
      }
    }
    return "";
  }

  /**
   * @brief The top-left texel of a loaded 2 x 2 image, as RGBA bytes.
   *        Textures are uploaded bottom row first, so it is texel 2.
   */
  std::vector<unsigned char> topLeftTexel(const std::string &name) {
    // Seven in every channel when there is nothing to read: no test
    // image holds it.
    std::vector<unsigned char> texel(4, 7);
    OkTexture *texture = OkTextureHandler::getInstance()->getTexture(name);
    if (texture == nullptr) {
      return texel;
    }
    std::vector<unsigned char> pixels(
        static_cast<size_t>(texture->getWidth() * texture->getHeight() * 4), 0);
    texture->bind();
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    OkTextureHandler::getInstance()->removeReference(name);
    if (pixels.size() >= 12) {
      texel.assign(pixels.begin() + 8, pixels.begin() + 12);
    }
    return texel;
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

  // 2 x 2: `first` at the top left, then green, blue and white.
  std::vector<unsigned char> tinyPng(unsigned char firstRed   = 255,
                                     unsigned char firstGreen = 0) {
    std::vector<unsigned char> rgba = {firstRed, firstGreen, 0,   255, 0,   255,
                                       0,        255,        0,   0,   255, 255,
                                       255,      255,        255, 255};
    std::vector<unsigned char> png;
    OkMcpImage::encodePng(rgba, 2, 2, png);
    return png;
  }

  void writeBytes(const std::string                &file,
                  const std::vector<unsigned char> &bytes) {
    std::ofstream out(file.c_str(), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  }

  // Move a file's last write time a minute on, as an exporter writing it
  // again would: two writes within the clock's step look the same.
  void touchLater(const std::string &file) {
    std::filesystem::file_time_type when =
        std::filesystem::last_write_time(file);
    std::filesystem::last_write_time(file, when + std::chrono::seconds(60));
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
  std::string name = loadedFor(path, "#image0");
  REQUIRE_FALSE(name.empty());
  // Range 0 is drawn from it.
  REQUIRE(result.item->getRangeTextureName(0) == name);
  // The item holds the only reference: gone with it.
  delete result.item;
  REQUIRE_FALSE(textureLoaded(name));
  testRemoveDir(dir);
}

TEST_CASE("A .gltf's image file beside it is loaded, its URI decoded",
          "[gltf-texture]") {
  TestGLFWContext            context;
  std::string                dir = testFreshDir("gltf-external");
  std::vector<unsigned char> png = tinyPng();
  std::string image = (std::filesystem::path(dir) / "skin tex.png").string();
  writeBytes(image, png);
  TestGltf g;
  addTexturedTriangle(&g, g.addImageUri("skin%20tex.png"));
  std::string path = dir + "/prop.gltf";
  REQUIRE(g.writeGltf(path));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(path, &result));
  REQUIRE(result.unsupported.empty());
  std::string name = loadedFor(image, "@");
  REQUIRE_FALSE(name.empty());
  REQUIRE(result.item->getRangeTextureName(0) == name);
  delete result.item;
  REQUIRE_FALSE(textureLoaded(name));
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

TEST_CASE("A .glb exported again shows its new image, not the cached one",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-reexport");
  std::string     path = dir + "/atlas.glb";
  TestGltf        red;
  addTexturedTriangle(&red, red.addImageInBuffer(tinyPng(255, 0)));
  REQUIRE(red.writeGlb(path));
  OkGltfImporter::Result first;
  REQUIRE(OkGltfImporter::importFile(path, &first));
  std::string before = first.item->getRangeTextureName(0);
  REQUIRE(topLeftTexel(before)[1] == 0);

  // The same name, a different image, while the first item still lives.
  TestGltf yellow;
  addTexturedTriangle(&yellow, yellow.addImageInBuffer(tinyPng(255, 255)));
  REQUIRE(yellow.writeGlb(path));
  touchLater(path);
  OkGltfImporter::Result second;
  REQUIRE(OkGltfImporter::importFile(path, &second));
  std::string after = second.item->getRangeTextureName(0);
  REQUIRE(after != before);
  REQUIRE(topLeftTexel(after)[1] == 255);
  // The first item keeps drawing what it was imported with.
  REQUIRE(topLeftTexel(before)[1] == 0);
  delete first.item;
  delete second.item;
  testRemoveDir(dir);
}

TEST_CASE("A relative and an absolute path to one file share one upload",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir  = testFreshDir("gltf-spellings");
  std::string     path = dir + "/atlas.glb";
  TestGltf        g;
  addTexturedTriangle(&g, g.addImageInBuffer(tinyPng()));
  REQUIRE(g.writeGlb(path));
  OkGltfImporter::Result absolute;
  REQUIRE(OkGltfImporter::importFile(path, &absolute));
  std::string relative =
      std::filesystem::relative(path, std::filesystem::current_path()).string();
  OkGltfImporter::Result other;
  REQUIRE(OkGltfImporter::importFile(relative, &other));
  REQUIRE(absolute.item->getRangeTextureName(0) ==
          other.item->getRangeTextureName(0));
  delete absolute.item;
  delete other.item;
  testRemoveDir(dir);
}

TEST_CASE("An image file rewritten beside a .gltf is read again",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir   = testFreshDir("gltf-image-rewritten");
  std::string     image = dir + "/skin.png";
  writeBytes(image, tinyPng(255, 0));
  TestGltf g;
  addTexturedTriangle(&g, g.addImageUri("skin.png"));
  REQUIRE(g.writeGltf(dir + "/prop.gltf"));
  OkGltfImporter::Result first;
  REQUIRE(OkGltfImporter::importFile(dir + "/prop.gltf", &first));
  writeBytes(image, tinyPng(255, 255));
  touchLater(image);
  OkGltfImporter::Result second;
  REQUIRE(OkGltfImporter::importFile(dir + "/prop.gltf", &second));
  std::string before = first.item->getRangeTextureName(0);
  std::string after  = second.item->getRangeTextureName(0);
  REQUIRE_FALSE(before.empty());
  REQUIRE(after != before);
  REQUIRE(topLeftTexel(before)[1] == 0);
  REQUIRE(topLeftTexel(after)[1] == 255);
  delete first.item;
  delete second.item;
  testRemoveDir(dir);
}

TEST_CASE("Image URIs: file:// and absolute paths load, undecodable files "
          "are listed",
          "[gltf-texture]") {
  TestGLFWContext context;
  std::string     dir   = testFreshDir("gltf-image-uris");
  std::string     image = dir + "/skin.png";
  writeBytes(image, tinyPng());

  SECTION("absolute path") {
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri(image));
    REQUIRE(g.writeGltf(dir + "/a.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/a.gltf", &result));
    REQUIRE(result.unsupported.empty());
    REQUIRE_FALSE(result.item->getRangeTextureName(0).empty());
    delete result.item;
  }
  SECTION("file:// URI") {
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri("file://" + image));
    REQUIRE(g.writeGltf(dir + "/b.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/b.gltf", &result));
    REQUIRE(result.unsupported.empty());
    REQUIRE_FALSE(result.item->getRangeTextureName(0).empty());
    delete result.item;
  }
  SECTION("file://localhost/ URI") {
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri("file://localhost" + image));
    REQUIRE(g.writeGltf(dir + "/d.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/d.gltf", &result));
    REQUIRE(result.unsupported.empty());
    REQUIRE_FALSE(result.item->getRangeTextureName(0).empty());
    delete result.item;
  }
  SECTION("a file that is not an image") {
    std::vector<unsigned char> junk = {'n', 'o', 't', ' ', 'a',
                                       ' ', 'p', 'n', 'g'};
    writeBytes(dir + "/junk.png", junk);
    TestGltf g;
    addTexturedTriangle(&g, g.addImageUri("junk.png"));
    REQUIRE(g.writeGltf(dir + "/c.gltf"));
    OkGltfImporter::Result result;
    REQUIRE(OkGltfImporter::importFile(dir + "/c.gltf", &result));
    REQUIRE(mentions(result.unsupported, "junk.png"));
    REQUIRE(mentions(result.unsupported, "could not be decoded"));
    REQUIRE(result.item->getRangeTextureName(0).empty());
    delete result.item;
  }
  testRemoveDir(dir);
}

TEST_CASE("OPAQUE is opaque; a cutoff other than 0.5 is listed",
          "[gltf-texture]") {
  TestGLFWContext    context;
  std::string        dir = testFreshDir("gltf-opaque");
  TestGltf           g;
  std::vector<float> pos = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  int                p   = g.addFloats(pos, "VEC3", 3);
  nlohmann::json     opaque;
  opaque["alphaMode"] = "OPAQUE";
  g.addMaterial(opaque);
  nlohmann::json mask;
  mask["alphaMode"]   = "MASK";
  mask["alphaCutoff"] = 0.25f;
  g.addMaterial(mask);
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
  REQUIRE(g.writeGlb(dir + "/opaque.glb"));

  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/opaque.glb", &result));
  REQUIRE(result.item->getRangeMaterial(0)->blend == OK_BLEND_OPAQUE);
  REQUIRE(result.item->getRangeMaterial(1)->blend == OK_BLEND_CUTOUT);
  REQUIRE(mentions(result.unsupported, "alpha cutoffs other than 0.5"));
  delete result.item;
  testRemoveDir(dir);
}
