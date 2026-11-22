// src/okinawa/exporters/gltf.cpp
#include "gltf.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>

using nlohmann::json;

OkGltfExporter::Primitive::Primitive() : baseColor({1.0f, 1.0f, 1.0f, 1.0f}) {}

float OkGltfExporter::srgbToLinear(float srgb) {
  if (srgb <= 0.04045f) {
    return srgb / 12.92f;
  }
  return std::pow((srgb + 0.055f) / 1.055f, 2.4f);
}

namespace {

  const int FLOAT          = 5126;
  const int UNSIGNED_SHORT = 5123;
  const int UNSIGNED_INT   = 5125;
  const int ARRAY_BUFFER   = 34962;
  const int INDEX_BUFFER   = 34963;

  // The buffer and its views, and the accessors over them.
  struct Writer {
    json                       doc;
    std::vector<unsigned char> bin;

    int view(const void *bytes, size_t size, int target) {
      while (bin.size() % 4 != 0) {
        bin.push_back(0);
      }
      size_t               offset = bin.size();
      const unsigned char *data   = static_cast<const unsigned char *>(bytes);
      bin.insert(bin.end(), data, data + size);
      json v;
      v["buffer"]     = 0;
      v["byteOffset"] = offset;
      v["byteLength"] = size;
      if (target != 0) {
        v["target"] = target;
      }
      doc["bufferViews"].push_back(v);
      return static_cast<int>(doc["bufferViews"].size()) - 1;
    }

    int accessor(int bufferView, int componentType, size_t count,
                 const std::string &type) {
      json a;
      a["bufferView"]    = bufferView;
      a["componentType"] = componentType;
      a["count"]         = count;
      a["type"]          = type;
      doc["accessors"].push_back(a);
      return static_cast<int>(doc["accessors"].size()) - 1;
    }
  };

  bool fail(std::string *error, const std::string &message) {
    if (error != nullptr) {
      *error = message;
    }
    return false;
  }

  bool finite(float value) {
    return std::isfinite(value);
  }

  bool finiteMatrix(const glm::mat4 &m) {
    for (int c = 0; c < 4; c++) {
      for (int r = 0; r < 4; r++) {
        if (!finite(m[c][r])) {
          return false;
        }
      }
    }
    return true;
  }

  void put32(std::vector<unsigned char> *out, uint32_t value) {
    for (int i = 0; i < 4; i++) {
      out->push_back(static_cast<unsigned char>((value >> (8 * i)) & 0xff));
    }
  }

}  // namespace

bool OkGltfExporter::toGlb(const Model                &model,
                           std::vector<unsigned char> *bytes,
                           std::string                *error) {
  if (model.primitives.empty()) {
    return fail(error, "the model has no primitives");
  }
  int  bones   = model.skeleton.getBoneCount();
  bool skinned = bones > 0;
  if (!skinned && !model.inverseBind.empty()) {
    return fail(error, "inverseBind needs a skeleton");
  }
  if (skinned && !model.inverseBind.empty() &&
      static_cast<int>(model.inverseBind.size()) != bones) {
    return fail(error, "inverseBind needs one matrix per bone");
  }
  // Bones need no check: OkSkeleton::addBone refuses a transform that is
  // not finite and keeps every rotation unit length.
  for (size_t b = 0; b < model.inverseBind.size(); b++) {
    if (!finiteMatrix(model.inverseBind[b])) {
      return fail(error, "inverse bind matrix " + std::to_string(b) +
                             " is not finite");
    }
  }
  for (size_t p = 0; p < model.primitives.size(); p++) {
    const Primitive &prim  = model.primitives[p];
    std::string      where = "primitive " + std::to_string(p) + ": ";
    if (prim.positions.empty() || prim.positions.size() % 3 != 0) {
      return fail(error, where + "positions need three values a vertex");
    }
    size_t count = prim.positions.size() / 3;
    if (!prim.normals.empty() && prim.normals.size() != prim.positions.size()) {
      return fail(error, where + "normals need three values a vertex");
    }
    if (prim.indices.empty() || prim.indices.size() % 3 != 0) {
      return fail(error, where + "indices need three a triangle");
    }
    for (size_t i = 0; i < prim.indices.size(); i++) {
      if (prim.indices[i] >= count) {
        return fail(error, where + "index " + std::to_string(prim.indices[i]) +
                               " is past its " + std::to_string(count) +
                               " vertices");
      }
    }
    if (skinned &&
        (prim.joints.size() != count * 4 || prim.weights.size() != count * 4)) {
      return fail(error,
                  where + "joints and weights need four values a vertex");
    }
    if (!skinned && (!prim.joints.empty() || !prim.weights.empty())) {
      return fail(error, where + "joints and weights need a skeleton");
    }
    for (size_t v = 0; v < count; v++) {
      std::string vertex = where + "vertex " + std::to_string(v) + ": ";
      if (!finite(prim.positions[v * 3]) ||
          !finite(prim.positions[v * 3 + 1]) ||
          !finite(prim.positions[v * 3 + 2])) {
        return fail(error, vertex + "position is not finite");
      }
      if (!prim.normals.empty()) {
        glm::vec3 n(prim.normals[v * 3], prim.normals[v * 3 + 1],
                    prim.normals[v * 3 + 2]);
        if (!finite(n.x) || !finite(n.y) || !finite(n.z) ||
            glm::length(n) == 0.0f || !finite(glm::length(n))) {
          return fail(error, vertex + "normal is not finite or has no length");
        }
      }
      if (skinned) {
        float sum = 0.0f;
        for (size_t k = 0; k < 4; k++) {
          float w = prim.weights[v * 4 + k];
          if (!finite(w) || w < 0.0f) {
            return fail(error,
                        vertex + "weights must be finite and not negative");
          }
          sum += w;
        }
        if (!(sum > 0.0f)) {
          return fail(error, vertex + "weights sum to 0");
        }
        if (!finite(sum)) {
          return fail(error, vertex + "weights sum is not finite");
        }
      }
    }
    for (size_t i = 0; i < prim.joints.size(); i++) {
      float j = prim.joints[i];
      if (!(j >= 0.0f) || j >= static_cast<float>(bones) ||
          j != std::floor(j)) {
        return fail(error,
                    where + "joint " + std::to_string(static_cast<int>(j)) +
                        " is not a bone of the " + std::to_string(bones));
      }
    }
  }

  Writer w;
  w.doc["asset"]["version"] = "2.0";
  w.doc["asset"]["generator"] =
      model.generator.empty() ? "okinawa OkGltfExporter" : model.generator;
  if (!model.extras.empty()) {
    json extras = json::object();
    for (std::map<std::string, std::string>::const_iterator it =
             model.extras.begin();
         it != model.extras.end(); ++it) {
      extras[it->first] = it->second;
    }
    w.doc["asset"]["extras"] = extras;
  }
  w.doc["accessors"]   = json::array();
  w.doc["bufferViews"] = json::array();
  w.doc["nodes"]       = json::array();
  w.doc["materials"]   = json::array();
  json sceneNodes      = json::array();

  // Bones first, so a bone's node index is its bone index.
  for (int b = 0; b < bones; b++) {
    const OkBone &bone = model.skeleton.getBone(b);
    json          node;
    node["name"]        = bone.name;
    node["translation"] = {bone.translation.x, bone.translation.y,
                           bone.translation.z};
    node["rotation"]    = {bone.rotation.x, bone.rotation.y, bone.rotation.z,
                           bone.rotation.w};
    node["scale"]       = {bone.scale.x, bone.scale.y, bone.scale.z};
    w.doc["nodes"].push_back(node);
    if (bone.parent < 0) {
      sceneNodes.push_back(b);
    } else {
      w.doc["nodes"][static_cast<size_t>(bone.parent)]["children"].push_back(b);
    }
  }

  json primitives = json::array();
  for (size_t p = 0; p < model.primitives.size(); p++) {
    const Primitive &prim  = model.primitives[p];
    size_t           count = prim.positions.size() / 3;
    json             attributes;
    int              position =
        w.accessor(w.view(prim.positions.data(),
                          prim.positions.size() * sizeof(float), ARRAY_BUFFER),
                   FLOAT, count, "VEC3");
    std::array<float, 3> low  = {prim.positions[0], prim.positions[1],
                                 prim.positions[2]};
    std::array<float, 3> high = low;
    for (size_t i = 0; i < prim.positions.size(); i++) {
      low[i % 3]  = std::min(low[i % 3], prim.positions[i]);
      high[i % 3] = std::max(high[i % 3], prim.positions[i]);
    }
    w.doc["accessors"][static_cast<size_t>(position)]["min"] = low;
    w.doc["accessors"][static_cast<size_t>(position)]["max"] = high;
    attributes["POSITION"]                                   = position;
    if (!prim.normals.empty()) {
      // Unit length, as glTF wants them.
      std::vector<float> normals(prim.normals.size());
      for (size_t v = 0; v < count; v++) {
        glm::vec3 n        = glm::normalize(glm::vec3(prim.normals[v * 3],
                                                      prim.normals[v * 3 + 1],
                                                      prim.normals[v * 3 + 2]));
        normals[v * 3]     = n.x;
        normals[v * 3 + 1] = n.y;
        normals[v * 3 + 2] = n.z;
      }
      attributes["NORMAL"] = w.accessor(
          w.view(normals.data(), normals.size() * sizeof(float), ARRAY_BUFFER),
          FLOAT, count, "VEC3");
    }
    if (skinned) {
      std::vector<uint16_t> joints(prim.joints.size());
      for (size_t i = 0; i < joints.size(); i++) {
        joints[i] = static_cast<uint16_t>(prim.joints[i]);
      }
      attributes["JOINTS_0"] = w.accessor(
          w.view(joints.data(), joints.size() * sizeof(uint16_t), ARRAY_BUFFER),
          UNSIGNED_SHORT, count, "VEC4");
      // Each vertex's weights add up to one, as glTF wants them.
      std::vector<float> weights(prim.weights);
      for (size_t v = 0; v < count; v++) {
        float sum = weights[v * 4] + weights[v * 4 + 1] + weights[v * 4 + 2] +
                    weights[v * 4 + 3];
        for (size_t k = 0; k < 4; k++) {
          weights[v * 4 + k] /= sum;
        }
      }
      attributes["WEIGHTS_0"] = w.accessor(
          w.view(weights.data(), weights.size() * sizeof(float), ARRAY_BUFFER),
          FLOAT, count, "VEC4");
    }
    int  indices = w.accessor(w.view(prim.indices.data(),
                                     prim.indices.size() * sizeof(unsigned int),
                                     INDEX_BUFFER),
                              UNSIGNED_INT, prim.indices.size(), "SCALAR");
    json material;
    material["name"]                                    = prim.materialName;
    material["pbrMetallicRoughness"]["baseColorFactor"] = {
        srgbToLinear(prim.baseColor[0]), srgbToLinear(prim.baseColor[1]),
        srgbToLinear(prim.baseColor[2]), prim.baseColor[3]};
    material["pbrMetallicRoughness"]["metallicFactor"]  = 0.0;
    material["pbrMetallicRoughness"]["roughnessFactor"] = 1.0;
    if (prim.baseColor[3] < 1.0f) {
      // Alpha below one is coverage only when the material says it blends.
      material["alphaMode"] = "BLEND";
    }
    w.doc["materials"].push_back(material);
    json primitive;
    primitive["attributes"] = attributes;
    primitive["indices"]    = indices;
    primitive["material"]   = static_cast<int>(p);
    primitive["mode"]       = 4;
    primitives.push_back(primitive);
  }
  json mesh;
  mesh["name"]       = model.name;
  mesh["primitives"] = primitives;
  w.doc["meshes"]    = json::array({mesh});

  json body;
  body["name"] = model.name.empty() ? std::string("mesh") : model.name;
  body["mesh"] = 0;
  if (skinned) {
    std::vector<glm::mat4> binds = model.inverseBind;
    if (binds.empty()) {
      std::vector<glm::mat4> world;
      model.skeleton.worldTransforms(model.skeleton.restPose(), &world);
      for (size_t b = 0; b < world.size(); b++) {
        binds.push_back(glm::inverse(world[b]));
      }
    }
    for (size_t b = 0; b < binds.size(); b++) {
      if (!finiteMatrix(binds[b])) {
        return fail(error, "inverse bind matrix " + std::to_string(b) +
                               " is not finite (a bone's rest transform does "
                               "not invert)");
      }
    }
    int matrices =
        w.accessor(w.view(binds.data(), binds.size() * sizeof(glm::mat4), 0),
                   FLOAT, binds.size(), "MAT4");
    json skin;
    skin["joints"] = json::array();
    for (int b = 0; b < bones; b++) {
      skin["joints"].push_back(b);
    }
    skin["inverseBindMatrices"] = matrices;
    // The skeleton's root, named only when there is one: with several,
    // no single node is the common root glTF asks for.
    if (sceneNodes.size() == 1) {
      skin["skeleton"] = sceneNodes[0];
    }
    w.doc["skins"] = json::array({skin});
    body["skin"]   = 0;
  }
  w.doc["nodes"].push_back(body);
  sceneNodes.push_back(static_cast<int>(w.doc["nodes"].size()) - 1);
  json scene;
  scene["nodes"]  = sceneNodes;
  w.doc["scenes"] = json::array({scene});
  w.doc["scene"]  = 0;
  while (w.bin.size() % 4 != 0) {
    w.bin.push_back(0);
  }
  json buffer;
  buffer["byteLength"] = w.bin.size();
  w.doc["buffers"]     = json::array({buffer});

  std::string text = w.doc.dump();
  while (text.size() % 4 != 0) {
    text.push_back(' ');
  }
  std::vector<unsigned char> out;
  put32(&out, 0x46546C67u);  // "glTF"
  put32(&out, 2u);
  put32(&out, static_cast<uint32_t>(12 + 8 + text.size() + 8 + w.bin.size()));
  put32(&out, static_cast<uint32_t>(text.size()));
  put32(&out, 0x4E4F534Au);  // "JSON"
  out.insert(out.end(), text.begin(), text.end());
  put32(&out, static_cast<uint32_t>(w.bin.size()));
  put32(&out, 0x004E4942u);  // "BIN\0"
  out.insert(out.end(), w.bin.begin(), w.bin.end());
  *bytes = out;
  return true;
}

bool OkGltfExporter::writeGlb(const Model &model, const std::string &path,
                              std::string *error) {
  std::vector<unsigned char> bytes;
  if (!toGlb(model, &bytes, error)) {
    return false;
  }
  std::ofstream file(path.c_str(), std::ios::binary | std::ios::trunc);
  if (!file) {
    return fail(error, "cannot write " + path);
  }
  file.write(reinterpret_cast<const char *>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  if (!file) {
    return fail(error, "cannot write " + path);
  }
  return true;
}
