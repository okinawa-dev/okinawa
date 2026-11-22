// tests/ok-gltf-unsupported-test.cpp
#include "okinawa/importers/gltf.hpp"
#include "okinawa/item/item.hpp"
#include "okinawa/mcp/mcp-image.hpp"
#include "test-gltf.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <fstream>
#include <string>
#include <vector>

namespace {

  bool mentions(const std::vector<std::string> &lines,
                const std::string              &part) {
    for (size_t i = 0; i < lines.size(); i++) {
      if (lines[i].find(part) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  std::vector<float> triangle(float z) {
    std::vector<float> pos = {0, 0, z, 1, 0, z, 0, 1, z};
    return pos;
  }

  // A file with something of every kind the engine leaves out.
  TestGltf everythingElse() {
    TestGltf g;
    int      plain = g.addFloats(triangle(0), "VEC3", 3);
    int      moved = g.addFloats(triangle(1), "VEC3", 3);

    nlohmann::json material;
    material["pbrMetallicRoughness"]["metallicFactor"]                   = 0.4f;
    material["pbrMetallicRoughness"]["roughnessFactor"]                  = 0.3f;
    material["extensions"]["KHR_materials_clearcoat"]["clearcoatFactor"] = 1;
    g.addMaterial(material);
    g.doc["extensionsUsed"] =
        nlohmann::json::array({"KHR_materials_clearcoat"});

    nlohmann::json triangles;
    triangles["attributes"]["POSITION"] = plain;
    triangles["material"]               = 0;
    nlohmann::json points;
    points["attributes"]["POSITION"] = plain;
    points["mode"]                   = 0;
    nlohmann::json morphing;
    morphing["attributes"]["POSITION"] = plain;
    nlohmann::json target;
    target["POSITION"]  = moved;
    morphing["targets"] = nlohmann::json::array({target});
    nlohmann::json mesh;
    mesh["primitives"] = nlohmann::json::array({triangles, points});
    g.addMesh(mesh);
    nlohmann::json node;
    node["mesh"] = 0;
    g.addNode(node, -1);
    // Every primitive of a mesh has the same number of morph targets, so
    // the morphing one is a mesh of its own.
    nlohmann::json morphed;
    morphed["primitives"] = nlohmann::json::array({morphing});
    g.addMesh(morphed);
    nlohmann::json morphNode;
    morphNode["mesh"] = 1;
    g.addNode(morphNode, -1);

    nlohmann::json camera;
    camera["type"]                 = "perspective";
    camera["perspective"]["yfov"]  = 0.8f;
    camera["perspective"]["znear"] = 0.1f;
    g.doc["cameras"]               = nlohmann::json::array({camera});
    nlohmann::json eye;
    eye["camera"] = 0;
    g.addNode(eye, -1);

    // An animation, as every rigged file from an exporter carries.
    std::vector<float> times = {0, 1};
    std::vector<float> turns = {0, 0, 0, 1, 0, 0, 0, 1};
    nlohmann::json     sampler;
    sampler["input"]  = g.addFloats(times, "SCALAR", 1);
    sampler["output"] = g.addFloats(turns, "VEC4", 4);
    nlohmann::json channel;
    channel["sampler"]        = 0;
    channel["target"]["node"] = 0;
    channel["target"]["path"] = "rotation";
    nlohmann::json animation;
    animation["name"]     = "Idle";
    animation["samplers"] = nlohmann::json::array({sampler});
    animation["channels"] = nlohmann::json::array({channel});
    g.doc["animations"]   = nlohmann::json::array({animation});
    return g;
  }

}  // namespace

TEST_CASE("What a file holds and the engine ignores is listed",
          "[gltf-unsupported]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-unsupported");
  REQUIRE(everythingElse().writeGlb(dir + "/all.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/all.glb", &result));
  // The triangles and the morphing primitive (without its targets).
  REQUIRE(result.primitiveCount == 2);
  REQUIRE(mentions(result.unsupported, "1 animation(s) ignored"));
  REQUIRE(mentions(result.unsupported, "1 camera(s) ignored"));
  REQUIRE(mentions(result.unsupported, "KHR_materials_clearcoat"));
  REQUIRE(mentions(result.unsupported, "morph targets ignored"));
  REQUIRE(mentions(result.unsupported, "only triangle lists"));
  REQUIRE(mentions(result.unsupported, "metallic and roughness ignored on 1"));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A clean file lists nothing", "[gltf-unsupported]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-clean");
  TestGltf        g;
  nlohmann::json  primitive;
  primitive["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  REQUIRE(g.writeGlb(dir + "/clean.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/clean.glb", &result));
  REQUIRE(result.unsupported.empty());
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("A non-metallic, fully rough material is a plain colour",
          "[gltf-unsupported]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-plain-material");
  // What OkGltfExporter writes: metallic 0, roughness 1, no textures. A
  // rougher-than-plain material, or a texture, is still listed.
  float          metallic = GENERATE(0.0f, 1.0f);
  float          rough    = GENERATE(1.0f, 0.5f);
  TestGltf       g;
  nlohmann::json primitive;
  primitive["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
  primitive["material"]               = 0;
  nlohmann::json material;
  material["pbrMetallicRoughness"]["metallicFactor"]  = metallic;
  material["pbrMetallicRoughness"]["roughnessFactor"] = rough;
  g.addMaterial(material);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  REQUIRE(g.writeGlb(dir + "/plain.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/plain.glb", &result));
  REQUIRE(mentions(result.unsupported, "metallic and roughness") ==
          (rough != 1.0f));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Files that cannot be imported say why", "[gltf-unsupported]") {
  TestGLFWContext        context;
  std::string            dir = testFreshDir("gltf-errors");
  OkGltfImporter::Result result;

  SECTION("not glTF at all") {
    std::ofstream text((dir + "/hello.gltf").c_str());
    text << "hello";
    text.close();
    REQUIRE_FALSE(OkGltfImporter::importFile(dir + "/hello.gltf", &result));
    REQUIRE_FALSE(result.error.empty());
  }
  SECTION("nothing but points") {
    TestGltf       g;
    nlohmann::json points;
    points["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
    points["mode"]                   = 0;
    nlohmann::json mesh;
    mesh["primitives"] = nlohmann::json::array({points});
    g.addMesh(mesh);
    nlohmann::json node;
    node["mesh"] = 0;
    g.addNode(node, -1);
    REQUIRE(g.writeGlb(dir + "/points.glb"));
    REQUIRE_FALSE(OkGltfImporter::importFile(dir + "/points.glb", &result));
    REQUIRE(result.error.find("no triangles") != std::string::npos);
  }
  SECTION("more bones than the engine draws") {
    TestGltf               g;
    nlohmann::json         skin;
    std::vector<glm::mat4> binds;
    skin["joints"] = nlohmann::json::array();
    for (int i = 0; i < 129; i++) {
      nlohmann::json joint;
      joint["name"] = "j" + std::to_string(i);
      skin["joints"].push_back(g.addNode(joint, -1));
      binds.push_back(glm::mat4(1.0f));
    }
    skin["inverseBindMatrices"] = g.addMatrices(binds);
    g.addSkin(skin);
    std::vector<unsigned short> joints  = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<float>          weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    nlohmann::json              primitive;
    primitive["attributes"]["POSITION"]  = g.addFloats(triangle(0), "VEC3", 3);
    primitive["attributes"]["JOINTS_0"]  = g.addJoints(joints);
    primitive["attributes"]["WEIGHTS_0"] = g.addFloats(weights, "VEC4", 4);
    nlohmann::json mesh;
    mesh["primitives"] = nlohmann::json::array({primitive});
    g.addMesh(mesh);
    nlohmann::json body;
    body["mesh"] = 0;
    body["skin"] = 0;
    g.addNode(body, -1);
    REQUIRE(g.writeGlb(dir + "/huge.glb"));
    REQUIRE_FALSE(OkGltfImporter::importFile(dir + "/huge.glb", &result));
    REQUIRE(result.error.find("128") != std::string::npos);
  }
  REQUIRE(result.item == nullptr);
  testRemoveDir(dir);
}

TEST_CASE("A file that requires an extension that changes its data is refused",
          "[gltf-unsupported]") {
  std::string extension = GENERATE(
      std::string("EXT_meshopt_compression"),
      std::string("KHR_draco_mesh_compression"),
      std::string("KHR_texture_basisu"), std::string("EXT_texture_webp"),
      std::string("EXT_texture_avif"), std::string("ACME_vertex_compression"));
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-required");
  TestGltf        g;
  nlohmann::json  primitive;
  primitive["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  g.doc["extensionsUsed"]     = nlohmann::json::array({extension});
  g.doc["extensionsRequired"] = nlohmann::json::array({extension});
  REQUIRE(g.writeGlb(dir + "/packed.glb"));
  OkGltfImporter::Result result;
  REQUIRE_FALSE(OkGltfImporter::importFile(dir + "/packed.glb", &result));
  REQUIRE(result.item == nullptr);
  REQUIRE(result.error.find(extension) != std::string::npos);
  REQUIRE(result.error.find("requires") != std::string::npos);
  testRemoveDir(dir);
}

TEST_CASE("A file that requires an extension that only changes how it is "
          "drawn is imported, and the extension listed",
          "[gltf-unsupported]") {
  std::string     extension = GENERATE(std::string("KHR_texture_transform"),
                                       std::string("KHR_materials_unlit"),
                                       std::string("KHR_lights_punctual"));
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-required-drawn");
  TestGltf        g;
  nlohmann::json  primitive;
  primitive["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  g.doc["extensionsUsed"]     = nlohmann::json::array({extension});
  g.doc["extensionsRequired"] = nlohmann::json::array({extension});
  REQUIRE(g.writeGlb(dir + "/styled.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/styled.glb", &result));
  REQUIRE(result.item != nullptr);
  REQUIRE(mentions(result.unsupported, "required extension '" + extension +
                                           "' is not supported: drawn "
                                           "without it"));
  // Named once, not again as merely "ignored".
  REQUIRE_FALSE(
      mentions(result.unsupported, "extension '" + extension + "' ignored"));
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Quantized attributes, required, are read", "[gltf-unsupported]") {
  TestGLFWContext context;
  std::string     dir = testFreshDir("gltf-quantized");
  TestGltf        g;
  nlohmann::json  primitive;
  primitive["attributes"]["POSITION"] = g.addFloats(triangle(0), "VEC3", 3);
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  g.doc["extensionsUsed"] = nlohmann::json::array({"KHR_mesh_quantization"});
  g.doc["extensionsRequired"] =
      nlohmann::json::array({"KHR_mesh_quantization"});
  REQUIRE(g.writeGlb(dir + "/quantized.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/quantized.glb", &result));
  REQUIRE(result.unsupported.empty());
  delete result.item;
  testRemoveDir(dir);
}

TEST_CASE("Double sides, texture transforms and samplers are listed",
          "[gltf-unsupported]") {
  TestGLFWContext            context;
  std::string                dir = testFreshDir("gltf-surface");
  TestGltf                   g;
  std::vector<float>         uv   = {0, 0, 1, 0, 0, 1};
  std::vector<unsigned char> rgba = {255, 0, 0, 255};
  std::vector<unsigned char> png;
  OkMcpImage::encodePng(rgba, 1, 1, png);
  int            texture = g.addImageInBuffer(png);
  nlohmann::json sampler;
  sampler["magFilter"] = 9728;   // NEAREST
  sampler["wrapS"]     = 33071;  // CLAMP_TO_EDGE
  g.doc["samplers"]    = nlohmann::json::array({sampler});
  g.doc["textures"][static_cast<size_t>(texture)]["sampler"] = 0;
  nlohmann::json material;
  material["doubleSided"]                                       = true;
  material["pbrMetallicRoughness"]["baseColorTexture"]["index"] = texture;
  material["pbrMetallicRoughness"]["baseColorTexture"]["extensions"]
          ["KHR_texture_transform"]["scale"] = nlohmann::json::array({2, 2});
  g.addMaterial(material);
  g.doc["extensionsUsed"] = nlohmann::json::array({"KHR_texture_transform"});
  nlohmann::json primitive;
  primitive["attributes"]["POSITION"]   = g.addFloats(triangle(0), "VEC3", 3);
  primitive["attributes"]["TEXCOORD_0"] = g.addFloats(uv, "VEC2", 2);
  primitive["material"]                 = 0;
  nlohmann::json mesh;
  mesh["primitives"] = nlohmann::json::array({primitive});
  g.addMesh(mesh);
  nlohmann::json node;
  node["mesh"] = 0;
  g.addNode(node, -1);
  REQUIRE(g.writeGlb(dir + "/surface.glb"));
  OkGltfImporter::Result result;
  REQUIRE(OkGltfImporter::importFile(dir + "/surface.glb", &result));
  REQUIRE(mentions(result.unsupported, "double-sided"));
  REQUIRE(mentions(result.unsupported, "culls back faces"));
  REQUIRE(mentions(result.unsupported, "KHR_texture_transform"));
  REQUIRE(mentions(result.unsupported, "sampler settings"));
  delete result.item;
  testRemoveDir(dir);
}
