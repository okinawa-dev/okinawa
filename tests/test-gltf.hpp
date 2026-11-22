// tests/test-gltf.hpp
#ifndef TEST_GLTF_HPP
#define TEST_GLTF_HPP

#include "okinawa/animation/skeleton.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

/**
 * @brief A glTF 2.0 document built in memory by a test, written either
 *        as .gltf with its .bin or as one .glb.
 *
 * Every test asset is made here, from numbers the test states; nothing
 * is downloaded. Accessors, views and the binary buffer are handled;
 * nodes, meshes, materials and skins are plain JSON the test writes.
 */
class TestGltf {
public:
  nlohmann::json             doc;
  std::vector<unsigned char> bin;

  TestGltf() {
    doc["asset"]["version"] = "2.0";
    doc["accessors"]        = nlohmann::json::array();
    doc["bufferViews"]      = nlohmann::json::array();
    doc["nodes"]            = nlohmann::json::array();
    doc["meshes"]           = nlohmann::json::array();
    nlohmann::json scene;
    scene["nodes"] = nlohmann::json::array();
    doc["scenes"]  = nlohmann::json::array();
    doc["scenes"].push_back(scene);
    doc["scene"] = 0;
  }

  /** @brief Append bytes to the buffer, 4-aligned, as a buffer view. */
  int addView(const void *bytes, size_t size) {
    while (bin.size() % 4 != 0) {
      bin.push_back(0);
    }
    size_t               offset = bin.size();
    const unsigned char *data   = static_cast<const unsigned char *>(bytes);
    bin.insert(bin.end(), data, data + size);
    nlohmann::json view;
    view["buffer"]     = 0;
    view["byteOffset"] = offset;
    view["byteLength"] = size;
    doc["bufferViews"].push_back(view);
    return static_cast<int>(doc["bufferViews"].size()) - 1;
  }

  /** @brief Float data as an accessor: "SCALAR", "VEC2", "VEC3", ... */
  int addFloats(const std::vector<float> &values, const std::string &type,
                int components) {
    int            view = addView(values.data(), values.size() * sizeof(float));
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = 5126;  // FLOAT
    accessor["count"]         = values.size() / static_cast<size_t>(components);
    accessor["type"]          = type;
    if (type == "VEC3" || type == "SCALAR") {
      // Positions and animation times must carry their bounds.
      nlohmann::json low  = nlohmann::json::array();
      nlohmann::json high = nlohmann::json::array();
      for (int c = 0; c < components; c++) {
        float lo = values[static_cast<size_t>(c)];
        float hi = lo;
        for (size_t i = static_cast<size_t>(c); i < values.size();
             i += static_cast<size_t>(components)) {
          lo = std::min(lo, values[i]);
          hi = std::max(hi, values[i]);
        }
        low.push_back(lo);
        high.push_back(hi);
      }
      accessor["min"] = low;
      accessor["max"] = high;
    }
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  int addIndices(const std::vector<unsigned int> &values) {
    int view = addView(values.data(), values.size() * sizeof(unsigned int));
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = 5125;  // UNSIGNED_INT
    accessor["count"]         = values.size();
    accessor["type"]          = "SCALAR";
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  /** @brief Indices as unsigned shorts. */
  int addIndices16(const std::vector<unsigned short> &values) {
    int view = addView(values.data(), values.size() * sizeof(unsigned short));
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = 5123;  // UNSIGNED_SHORT
    accessor["count"]         = values.size();
    accessor["type"]          = "SCALAR";
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  /** @brief Indices as unsigned bytes. */
  int addIndices8(const std::vector<unsigned char> &values) {
    int            view = addView(values.data(), values.size());
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = 5121;  // UNSIGNED_BYTE
    accessor["count"]         = values.size();
    accessor["type"]          = "SCALAR";
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  /** @brief JOINTS_0 as unsigned shorts, four per vertex. */
  int addJoints(const std::vector<unsigned short> &values) {
    int view = addView(values.data(), values.size() * sizeof(unsigned short));
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = 5123;  // UNSIGNED_SHORT
    accessor["count"]         = values.size() / 4;
    accessor["type"]          = "VEC4";
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  /**
   * @brief Any accessor over raw bytes: `componentType` is the glTF code
   *        (5121 UNSIGNED_BYTE, 5123 UNSIGNED_SHORT, ...).
   */
  int addAccessor(const void *bytes, size_t size, int componentType,
                  size_t count, const std::string &type, bool normalized) {
    int            view = addView(bytes, size);
    nlohmann::json accessor;
    accessor["bufferView"]    = view;
    accessor["componentType"] = componentType;
    accessor["count"]         = count;
    accessor["type"]          = type;
    if (normalized) {
      accessor["normalized"] = true;
    }
    doc["accessors"].push_back(accessor);
    return static_cast<int>(doc["accessors"].size()) - 1;
  }

  /** @brief Matrices, column-major as glm keeps them. */
  int addMatrices(const std::vector<glm::mat4> &matrices) {
    std::vector<float> flat;
    for (size_t m = 0; m < matrices.size(); m++) {
      const float *values = glm::value_ptr(matrices[m]);
      for (int i = 0; i < 16; i++) {
        flat.push_back(values[i]);
      }
    }
    return addFloats(flat, "MAT4", 16);
  }

  /** @brief A node, under `parent` (-1: a root of the scene). */
  int addNode(const nlohmann::json &node, int parent) {
    doc["nodes"].push_back(node);
    int index = static_cast<int>(doc["nodes"].size()) - 1;
    if (parent < 0) {
      doc["scenes"][0]["nodes"].push_back(index);
    } else {
      doc["nodes"][static_cast<size_t>(parent)]["children"].push_back(index);
    }
    return index;
  }

  int addMesh(const nlohmann::json &mesh) {
    doc["meshes"].push_back(mesh);
    return static_cast<int>(doc["meshes"].size()) - 1;
  }

  int addMaterial(const nlohmann::json &material) {
    if (!doc.contains("materials")) {
      doc["materials"] = nlohmann::json::array();
    }
    doc["materials"].push_back(material);
    return static_cast<int>(doc["materials"].size()) - 1;
  }

  int addSkin(const nlohmann::json &skin) {
    if (!doc.contains("skins")) {
      doc["skins"] = nlohmann::json::array();
    }
    doc["skins"].push_back(skin);
    return static_cast<int>(doc["skins"].size()) - 1;
  }

  /** @brief A texture whose image lives in the buffer (a .glb's way). */
  int addImageInBuffer(const std::vector<unsigned char> &png) {
    int            view = addView(png.data(), png.size());
    nlohmann::json image;
    image["bufferView"] = view;
    image["mimeType"]   = "image/png";
    return addTexture(image);
  }

  /** @brief A texture whose image is a file, or a data URI. */
  int addImageUri(const std::string &uri) {
    nlohmann::json image;
    image["uri"] = uri;
    return addTexture(image);
  }

  /**
   * @brief Write `name.gltf` and `name.bin` next to it. With no binary
   *        data there is no buffer and no .bin (glTF wants a buffer's
   *        byteLength to be at least 1).
   */
  bool writeGltf(const std::string &gltfPath) const {
    std::filesystem::path file(gltfPath);
    std::string           binName = file.stem().string() + ".bin";
    nlohmann::json        out     = doc;
    bool                  binOk   = true;
    if (!bin.empty()) {
      nlohmann::json buffer;
      buffer["uri"]        = binName;
      buffer["byteLength"] = bin.size();
      out["buffers"]       = nlohmann::json::array();
      out["buffers"].push_back(buffer);
      std::ofstream binFile((file.parent_path() / binName).string().c_str(),
                            std::ios::binary | std::ios::trunc);
      binFile.write(reinterpret_cast<const char *>(bin.data()),
                    static_cast<std::streamsize>(bin.size()));
      binOk = static_cast<bool>(binFile);
    }
    std::ofstream text(gltfPath.c_str(), std::ios::binary | std::ios::trunc);
    text << out.dump(2);
    return binOk && static_cast<bool>(text);
  }

  /**
   * @brief Write one .glb: header, JSON chunk, binary chunk. With no
   *        binary data there is no buffer and no binary chunk.
   */
  bool writeGlb(const std::string &path) const {
    nlohmann::json out = doc;
    if (!bin.empty()) {
      nlohmann::json buffer;
      buffer["byteLength"] = bin.size();
      out["buffers"]       = nlohmann::json::array();
      out["buffers"].push_back(buffer);
    }
    std::string json = out.dump();
    while (json.size() % 4 != 0) {
      json += ' ';
    }
    std::vector<unsigned char> body = bin;
    while (body.size() % 4 != 0) {
      body.push_back(0);
    }
    size_t binChunk = 0;
    if (!body.empty()) {
      binChunk = 8 + body.size();
    }
    uint32_t total = static_cast<uint32_t>(12 + 8 + json.size() + binChunk);
    std::ofstream file(path.c_str(), std::ios::binary | std::ios::trunc);
    putU32(file, 0x46546C67u);  // "glTF"
    putU32(file, 2u);
    putU32(file, total);
    putU32(file, static_cast<uint32_t>(json.size()));
    putU32(file, 0x4E4F534Au);  // "JSON"
    file.write(json.data(), static_cast<std::streamsize>(json.size()));
    if (!body.empty()) {
      putU32(file, static_cast<uint32_t>(body.size()));
      putU32(file, 0x004E4942u);  // "BIN\0"
      file.write(reinterpret_cast<const char *>(body.data()),
                 static_cast<std::streamsize>(body.size()));
    }
    return static_cast<bool>(file);
  }

private:
  int addTexture(const nlohmann::json &image) {
    if (!doc.contains("images")) {
      doc["images"]   = nlohmann::json::array();
      doc["textures"] = nlohmann::json::array();
    }
    doc["images"].push_back(image);
    nlohmann::json texture;
    texture["source"] = static_cast<int>(doc["images"].size()) - 1;
    doc["textures"].push_back(texture);
    return static_cast<int>(doc["textures"].size()) - 1;
  }

  static void putU32(std::ofstream &file, uint32_t value) {
    unsigned char bytes[4];
    bytes[0] = static_cast<unsigned char>(value & 0xFFu);
    bytes[1] = static_cast<unsigned char>((value >> 8) & 0xFFu);
    bytes[2] = static_cast<unsigned char>((value >> 16) & 0xFFu);
    bytes[3] = static_cast<unsigned char>((value >> 24) & 0xFFu);
    file.write(reinterpret_cast<const char *>(bytes), 4);
  }
};

/**
 * @brief A fresh, empty directory under the system's temporary one.
 *
 * Unique per process and per call (the process id and a counter are in
 * its name), so two test runs at once, or two calls with the same name,
 * never share or remove each other's files.
 */
inline std::string testFreshDir(const std::string &name) {
  static int  calls = 0;
  std::string unique =
      std::to_string(static_cast<long>(getpid())) + "-" + std::to_string(calls);
  calls++;
  std::filesystem::path dir = std::filesystem::temp_directory_path() /
                              ("okinawa-test-" + name + "-" + unique);
  std::error_code       err;
  std::filesystem::remove_all(dir, err);
  std::filesystem::create_directories(dir, err);
  return dir.string();
}

inline void testRemoveDir(const std::string &dir) {
  std::error_code err;
  std::filesystem::remove_all(dir, err);
}

/** @brief Three numbers as a JSON array. */
inline nlohmann::json testVec3(float x, float y, float z) {
  nlohmann::json out = nlohmann::json::array();
  out.push_back(x);
  out.push_back(y);
  out.push_back(z);
  return out;
}

/** @brief A quaternion as glTF writes it: x, y, z, w. */
inline nlohmann::json testQuat(const glm::quat &q) {
  nlohmann::json out = nlohmann::json::array();
  out.push_back(q.x);
  out.push_back(q.y);
  out.push_back(q.z);
  out.push_back(q.w);
  return out;
}

/**
 * @brief The Quaternius-shaped rig, in miniature.
 *
 * Nodes (children in this order):
 *   0 RootNode
 *     1 Armature      rotation -90 deg about X, scale 100
 *       2 Root        joint, rotation +90 deg about X (world: scale 100)
 *         3 Spine     joint at (0, 0.01, 0); node pose turned 90 deg
 *                     about Z, bind pose straight (world (0, 1, 0))
 *           4 Spine_end  tip node at (0, 0.005, 0)
 *           5 Sword   rigid mesh 1 at (0, 0.003, 0)
 *         6 Foot      joint at (0.002, 0, 0), no weights
 *     7 BodyMesh      mesh 0, skin 0, rotation -90 deg X, scale 100
 *     8 LegsMesh      mesh 2, skin 1, same transform
 * Skin 0 lists joints Root, Spine, Foot; skin 1 lists Spine, Root, Foot.
 * With `legsDisagree`, skin 1's bind of Spine is moved half a metre.
 *
 * With `meshSpaceBinds`, skin 0 is written the way the real Quaternius
 * file is: its inverse binds lead from the BodyMesh node's own space
 * (IBM = inverse(jointBind) * bodyWorld) and the body's vertices and
 * normals are written in that space (scene (X, Y, Z) becomes
 * (X, -Z, Y) / 100; the normal (0, 0, 1) becomes (0, -1, 0)). Skin 1
 * stays scene-relative, so one file mixes both conventions. Either way
 * the import must give the same numbers.
 */
inline TestGltf testSkinnedScene(bool legsDisagree, bool meshSpaceBinds) {
  const float HALF_PI = 1.57079632679f;
  glm::quat   down    = glm::angleAxis(-HALF_PI, glm::vec3(1, 0, 0));
  glm::quat   up      = glm::angleAxis(HALF_PI, glm::vec3(1, 0, 0));
  glm::quat   bend    = glm::angleAxis(HALF_PI, glm::vec3(0, 0, 1));
  TestGltf    g;

  nlohmann::json rootNode;
  rootNode["name"] = "RootNode";
  g.addNode(rootNode, -1);
  nlohmann::json armature;
  armature["name"]     = "Armature";
  armature["rotation"] = testQuat(down);
  armature["scale"]    = testVec3(100, 100, 100);
  g.addNode(armature, 0);
  nlohmann::json root;
  root["name"]     = "Root";
  root["rotation"] = testQuat(up);
  g.addNode(root, 1);
  nlohmann::json spine;
  spine["name"]        = "Spine";
  spine["translation"] = testVec3(0, 0.01f, 0);
  spine["rotation"]    = testQuat(bend);
  g.addNode(spine, 2);
  nlohmann::json tip;
  tip["name"]        = "Spine_end";
  tip["translation"] = testVec3(0, 0.005f, 0);
  g.addNode(tip, 3);
  nlohmann::json sword;
  sword["name"]        = "Sword";
  sword["translation"] = testVec3(0, 0.003f, 0);
  sword["mesh"]        = 1;
  g.addNode(sword, 3);
  nlohmann::json foot;
  foot["name"]        = "Foot";
  foot["translation"] = testVec3(0.002f, 0, 0);
  g.addNode(foot, 2);
  nlohmann::json body;
  body["name"]     = "BodyMesh";
  body["mesh"]     = 0;
  body["skin"]     = 0;
  body["rotation"] = testQuat(down);
  body["scale"]    = testVec3(100, 100, 100);
  g.addNode(body, 0);
  nlohmann::json legs = body;
  legs["name"]        = "LegsMesh";
  legs["mesh"]        = 2;
  legs["skin"]        = 1;
  g.addNode(legs, 0);

  // Bind pose: the spine straight up from the root.
  glm::mat4 armatureWorld =
      OkSkeleton::compose(glm::vec3(0.0f), down, glm::vec3(100.0f));
  glm::mat4 rootBind =
      armatureWorld * OkSkeleton::compose(glm::vec3(0.0f), up, glm::vec3(1.0f));
  glm::mat4 spineBind =
      rootBind * OkSkeleton::compose(glm::vec3(0, 0.01f, 0),
                                     OkSkeleton::makeQuat(0, 0, 0, 1),
                                     glm::vec3(1.0f));
  glm::mat4 footBind =
      rootBind * OkSkeleton::compose(glm::vec3(0.002f, 0, 0),
                                     OkSkeleton::makeQuat(0, 0, 0, 1),
                                     glm::vec3(1.0f));
  std::vector<glm::mat4> bindsA;
  bindsA.push_back(glm::inverse(rootBind));
  bindsA.push_back(glm::inverse(spineBind));
  bindsA.push_back(glm::inverse(footBind));
  // The BodyMesh node's transform: the same as the armature's.
  glm::mat4 bodyWorld = armatureWorld;
  if (meshSpaceBinds) {
    for (size_t i = 0; i < bindsA.size(); i++) {
      bindsA[i] = bindsA[i] * bodyWorld;
    }
  }
  glm::mat4 legsSpine = spineBind;
  if (legsDisagree) {
    legsSpine =
        glm::translate(glm::mat4(1.0f), glm::vec3(0.5f, 0, 0)) * spineBind;
  }
  std::vector<glm::mat4> bindsB;
  bindsB.push_back(glm::inverse(legsSpine));
  bindsB.push_back(glm::inverse(rootBind));
  bindsB.push_back(glm::inverse(footBind));
  nlohmann::json skinA;
  skinA["joints"]              = nlohmann::json::array({2, 3, 6});
  skinA["inverseBindMatrices"] = g.addMatrices(bindsA);
  g.addSkin(skinA);
  nlohmann::json skinB;
  skinB["joints"]              = nlohmann::json::array({3, 2, 6});
  skinB["inverseBindMatrices"] = g.addMatrices(bindsB);
  g.addSkin(skinB);

  // Mesh 0, the body: a square around (0, 1.5, 0) in scene space, all on
  // Spine (skin 0's joint 1).
  std::vector<float> bodyPos = {-0.1f, 1.4f, 0, 0.1f,  1.4f, 0,
                                0.1f,  1.6f, 0, -0.1f, 1.6f, 0};
  std::vector<float> bodyNor = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
  if (meshSpaceBinds) {
    glm::mat4 toMesh = glm::inverse(bodyWorld);
    for (size_t v = 0; v < 4; v++) {
      glm::vec4 p = toMesh * glm::vec4(bodyPos[v * 3], bodyPos[v * 3 + 1],
                                       bodyPos[v * 3 + 2], 1.0f);
      glm::vec3 n = glm::normalize(
          glm::mat3(toMesh) *
          glm::vec3(bodyNor[v * 3], bodyNor[v * 3 + 1], bodyNor[v * 3 + 2]));
      bodyPos[v * 3]     = p.x;
      bodyPos[v * 3 + 1] = p.y;
      bodyPos[v * 3 + 2] = p.z;
      bodyNor[v * 3]     = n.x;
      bodyNor[v * 3 + 1] = n.y;
      bodyNor[v * 3 + 2] = n.z;
    }
  }
  std::vector<unsigned short> bodyJoints  = {1, 0, 0, 0, 1, 0, 0, 0,
                                             1, 0, 0, 0, 1, 0, 0, 0};
  std::vector<float>          bodyWeights = {1, 0, 0, 0, 1, 0, 0, 0,
                                             1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json              bodyPrim;
  bodyPrim["attributes"]["POSITION"]  = g.addFloats(bodyPos, "VEC3", 3);
  bodyPrim["attributes"]["NORMAL"]    = g.addFloats(bodyNor, "VEC3", 3);
  bodyPrim["attributes"]["JOINTS_0"]  = g.addJoints(bodyJoints);
  bodyPrim["attributes"]["WEIGHTS_0"] = g.addFloats(bodyWeights, "VEC4", 4);
  bodyPrim["indices"]                 = g.addIndices({0, 1, 2, 0, 2, 3});
  nlohmann::json bodyMesh;
  bodyMesh["name"]       = "Body";
  bodyMesh["primitives"] = nlohmann::json::array({bodyPrim});
  g.addMesh(bodyMesh);

  // Mesh 1, the sword: a triangle in the Sword node's own units.
  std::vector<float> swordPos = {0, 0, 0, 0.001f, 0, 0, 0, 0.001f, 0};
  nlohmann::json     swordPrim;
  swordPrim["attributes"]["POSITION"] = g.addFloats(swordPos, "VEC3", 3);
  nlohmann::json swordMesh;
  swordMesh["name"]       = "SwordMesh";
  swordMesh["primitives"] = nlohmann::json::array({swordPrim});
  g.addMesh(swordMesh);

  // Mesh 2, the legs: skin 1 numbers Spine 0 and Root 1; the middle
  // vertex rides the root, which carries weights in KayKit's rig too.
  std::vector<float>          legsPos = {0, 1.4f, 0, 0.1f, 1.4f, 0, 0, 1.5f, 0};
  std::vector<unsigned short> legsJoints = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
  std::vector<float> legsWeights         = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json     legsPrim;
  legsPrim["attributes"]["POSITION"]  = g.addFloats(legsPos, "VEC3", 3);
  legsPrim["attributes"]["JOINTS_0"]  = g.addJoints(legsJoints);
  legsPrim["attributes"]["WEIGHTS_0"] = g.addFloats(legsWeights, "VEC4", 4);
  nlohmann::json legsMesh;
  legsMesh["name"]       = "Legs";
  legsMesh["primitives"] = nlohmann::json::array({legsPrim});
  g.addMesh(legsMesh);

  nlohmann::json material;
  material["pbrMetallicRoughness"]["baseColorFactor"] =
      nlohmann::json::array({1.0f, 0.0f, 0.0f, 1.0f});
  g.addMaterial(material);
  g.doc["meshes"][0]["primitives"][0]["material"] = 0;
  return g;
}

/**
 * @brief The KayKit-shaped rig: identity nodes, Y up, a root joint at the
 *        origin with a hand joint at (0.5, 1, 0) and an unweighted
 *        "handslot" under it; bind pose equal to the node pose.
 *        One triangle near the hand, all on the hand.
 */
inline TestGltf testTPoseRig() {
  TestGltf       g;
  nlohmann::json rig;
  rig["name"] = "Rig";
  g.addNode(rig, -1);
  nlohmann::json root;
  root["name"] = "root";
  g.addNode(root, 0);
  nlohmann::json hand;
  hand["name"]        = "hand.r";
  hand["translation"] = testVec3(0.5f, 1.0f, 0.0f);
  g.addNode(hand, 1);
  nlohmann::json slot;
  slot["name"]        = "handslot.r";
  slot["translation"] = testVec3(0.0f, -0.1f, 0.0f);
  g.addNode(slot, 2);
  nlohmann::json body;
  body["name"] = "Body";
  body["mesh"] = 0;
  body["skin"] = 0;
  g.addNode(body, 0);

  std::vector<glm::mat4> binds;
  binds.push_back(glm::mat4(1.0f));
  binds.push_back(
      glm::inverse(glm::translate(glm::mat4(1.0f), glm::vec3(0.5f, 1.0f, 0))));
  binds.push_back(
      glm::inverse(glm::translate(glm::mat4(1.0f), glm::vec3(0.5f, 0.9f, 0))));
  nlohmann::json skin;
  skin["joints"]              = nlohmann::json::array({1, 2, 3});
  skin["inverseBindMatrices"] = g.addMatrices(binds);
  g.addSkin(skin);

  std::vector<float> pos = {0.5f, 1.0f, 0, 0.6f, 1.0f, 0, 0.5f, 1.1f, 0};
  std::vector<unsigned short> joints  = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  std::vector<float>          weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  nlohmann::json              prim;
  prim["attributes"]["POSITION"]  = g.addFloats(pos, "VEC3", 3);
  prim["attributes"]["JOINTS_0"]  = g.addJoints(joints);
  prim["attributes"]["WEIGHTS_0"] = g.addFloats(weights, "VEC4", 4);
  nlohmann::json mesh;
  mesh["name"]       = "Body";
  mesh["primitives"] = nlohmann::json::array({prim});
  g.addMesh(mesh);
  return g;
}

#endif  // TEST_GLTF_HPP
