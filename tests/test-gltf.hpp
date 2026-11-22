// tests/test-gltf.hpp
#ifndef TEST_GLTF_HPP
#define TEST_GLTF_HPP

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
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

#endif  // TEST_GLTF_HPP
