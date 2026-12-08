// src/okinawa/animation/skeleton.cpp
#include "skeleton.hpp"
#include "animation-json.hpp"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <vector>

namespace {

  // Below this a quaternion has no direction to normalise to.
  const float MIN_QUAT_LENGTH = 1e-6f;

  const char *const SKELETON_FORMAT = "okinawa-skeleton";

  bool isFinite(const glm::vec3 &v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }

  bool isFinite(const glm::quat &q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
           std::isfinite(q.w);
  }

  bool hasZero(const glm::vec3 &v) {
    return v.x == 0.0f || v.y == 0.0f || v.z == 0.0f;
  }

}  // namespace

const int OkSkeleton::FORMAT_VERSION;

OkBone::OkBone() {
  name        = "";
  parent      = -1;
  translation = glm::vec3(0.0f);
  rotation    = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  scale       = glm::vec3(1.0f);
}

OkSkeleton::OkSkeleton() {
  bones.clear();
}

glm::quat OkSkeleton::makeQuat(float x, float y, float z, float w) {
  glm::quat q;
  q.x = x;
  q.y = y;
  q.z = z;
  q.w = w;
  return q;
}

int OkSkeleton::addBone(const std::string &name, int parent,
                        const glm::vec3 &translation,
                        const glm::quat &rotation) {
  return addBone(name, parent, translation, rotation, glm::vec3(1.0f));
}

int OkSkeleton::addBone(const std::string &name, int parent,
                        const glm::vec3 &translation, const glm::quat &rotation,
                        const glm::vec3 &scale) {
  if (name.empty() || findBone(name) >= 0) {
    return -1;
  }
  if (parent < -1 || parent >= static_cast<int>(bones.size())) {
    return -1;
  }
  if (!isFinite(translation) || !isFinite(rotation) || !isFinite(scale) ||
      hasZero(scale)) {
    return -1;
  }
  float length = glm::length(rotation);
  if (!std::isfinite(length) || length < MIN_QUAT_LENGTH) {
    return -1;
  }
  OkBone bone;
  bone.name        = name;
  bone.parent      = parent;
  bone.translation = translation;
  bone.rotation    = rotation / length;
  bone.scale       = scale;
  bones.push_back(bone);
  return static_cast<int>(bones.size()) - 1;
}

void OkSkeleton::clear() {
  bones.clear();
}

int OkSkeleton::getBoneCount() const {
  return static_cast<int>(bones.size());
}

const OkBone &OkSkeleton::getBone(int index) const {
  if (index < 0 || index >= static_cast<int>(bones.size())) {
    return noBone;
  }
  return bones[static_cast<size_t>(index)];
}

int OkSkeleton::findBone(const std::string &name) const {
  for (size_t i = 0; i < bones.size(); i++) {
    if (bones[i].name == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

OkPose OkSkeleton::restPose() const {
  OkPose pose;
  for (size_t i = 0; i < bones.size(); i++) {
    pose.translations.push_back(bones[i].translation);
    pose.rotations.push_back(bones[i].rotation);
  }
  return pose;
}

bool OkSkeleton::worldTransforms(const OkPose           &pose,
                                 std::vector<glm::mat4> *out) const {
  if (out == nullptr || pose.translations.size() != bones.size() ||
      pose.rotations.size() != bones.size()) {
    return false;
  }
  out->assign(bones.size(), glm::mat4(1.0f));
  for (size_t i = 0; i < bones.size(); i++) {
    glm::mat4 local =
        compose(pose.translations[i], pose.rotations[i], bones[i].scale);
    int parent = bones[i].parent;
    if (parent < 0) {
      (*out)[i] = local;
    } else {
      (*out)[i] = (*out)[static_cast<size_t>(parent)] * local;
    }
  }
  return true;
}

bool OkSkeleton::blend(const OkPose &from, const OkPose &to, float weight,
                       OkPose *out) {
  if (out == nullptr || from.rotations.size() != to.rotations.size() ||
      from.translations.size() != to.translations.size() ||
      from.rotations.size() != from.translations.size()) {
    return false;
  }
  float along = std::isfinite(weight) ? weight : 0.0f;
  along       = std::min(std::max(along, 0.0f), 1.0f);
  OkPose mixed;
  mixed.translations.resize(from.translations.size());
  mixed.rotations.resize(from.rotations.size());
  for (size_t i = 0; i < from.rotations.size(); i++) {
    mixed.translations[i] =
        glm::mix(from.translations[i], to.translations[i], along);
    // glm::slerp flips one end when the two are more than half a turn
    // apart, so the mix takes the shorter arc.
    mixed.rotations[i] =
        glm::normalize(glm::slerp(from.rotations[i], to.rotations[i], along));
  }
  *out = mixed;
  return true;
}

glm::mat4 OkSkeleton::compose(const glm::vec3 &translation,
                              const glm::quat &rotation,
                              const glm::vec3 &scale) {
  glm::quat turn   = rotation;
  float     length = glm::length(turn);
  if (length < MIN_QUAT_LENGTH) {
    turn = makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  } else {
    turn = turn / length;
  }
  return glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(turn) *
         glm::scale(glm::mat4(1.0f), scale);
}

void OkSkeleton::decompose(const glm::mat4 &matrix, glm::vec3 *translation,
                           glm::quat *rotation, glm::vec3 *scale) {
  glm::vec3 axisX(matrix[0]);
  glm::vec3 axisY(matrix[1]);
  glm::vec3 axisZ(matrix[2]);
  glm::vec3 size(glm::length(axisX), glm::length(axisY), glm::length(axisZ));
  if (glm::dot(glm::cross(axisX, axisY), axisZ) < 0.0f) {
    size.x = -size.x;  // a mirror: one axis is flipped, say it is x
  }
  glm::quat turn = makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  if (std::fabs(size.x) > MIN_QUAT_LENGTH &&
      std::fabs(size.y) > MIN_QUAT_LENGTH &&
      std::fabs(size.z) > MIN_QUAT_LENGTH) {
    glm::mat3 axes(axisX / size.x, axisY / size.y, axisZ / size.z);
    turn = glm::normalize(glm::quat_cast(axes));
  }
  if (translation != nullptr) {
    *translation = glm::vec3(matrix[3]);
  }
  if (rotation != nullptr) {
    *rotation = turn;
  }
  if (scale != nullptr) {
    *scale = size;
  }
}

std::string OkSkeleton::toJson() const {
  nlohmann::json doc;
  int            version = FORMAT_VERSION;
  doc["format"]          = SKELETON_FORMAT;
  doc["version"]         = version;
  nlohmann::json list    = nlohmann::json::array();
  for (size_t i = 0; i < bones.size(); i++) {
    nlohmann::json bone;
    bone["name"] = bones[i].name;
    if (bones[i].parent < 0) {
      bone["parent"] = nullptr;
    } else {
      bone["parent"] = bones[static_cast<size_t>(bones[i].parent)].name;
    }
    bone["translation"] = okVec3Json(bones[i].translation);
    bone["rotation"]    = okQuatJson(bones[i].rotation);
    bone["scale"]       = okVec3Json(bones[i].scale);
    list.push_back(bone);
  }
  doc["bones"] = list;
  return doc.dump(2);
}

bool OkSkeleton::fromJson(const std::string &text, std::string *error) {
  nlohmann::json doc;
  try {
    doc = nlohmann::json::parse(text);
  } catch (const nlohmann::json::exception &e) {
    okSetError(error, std::string("Not JSON: ") + e.what());
    return false;
  }
  if (!doc.is_object() || !doc.contains("format") ||
      !doc["format"].is_string() ||
      doc["format"].get<std::string>() != SKELETON_FORMAT) {
    okSetError(error, "Not an okinawa-skeleton document");
    return false;
  }
  int version = 0;
  if (!doc.contains("version") || !okJsonInt(doc["version"], &version) ||
      version < 1 || version > FORMAT_VERSION) {
    okSetError(error, "Unsupported okinawa-skeleton version");
    return false;
  }
  if (!doc.contains("bones") || !doc["bones"].is_array() ||
      doc["bones"].empty()) {
    okSetError(error, "An okinawa-skeleton document needs a list of bones");
    return false;
  }
  const nlohmann::json &list = doc["bones"];
  OkSkeleton            parsed;
  for (size_t i = 0; i < list.size(); i++) {
    const nlohmann::json &bone  = list[i];
    std::string           where = "bone " + std::to_string(i);
    if (!bone.is_object() || !bone.contains("name") ||
        !bone.at("name").is_string() ||
        bone.at("name").get<std::string>().empty()) {
      okSetError(error, where + ": 'name' must be a non-empty string");
      return false;
    }
    std::string name = bone.at("name").get<std::string>();
    where += " ('";
    where += name;
    where += "')";
    int parent = -1;
    if (bone.contains("parent") && !bone.at("parent").is_null()) {
      if (!bone.at("parent").is_string()) {
        okSetError(error, where + ": 'parent' must be a bone name or null");
        return false;
      }
      std::string parentName = bone.at("parent").get<std::string>();
      parent                 = parsed.findBone(parentName);
      if (parent < 0) {
        std::string message = where;
        message += ": parent '";
        message += parentName;
        message += "' is not an earlier bone";
        okSetError(error, message);
        return false;
      }
    }
    glm::vec3 translation(0.0f);
    if (!bone.contains("translation") ||
        !okJsonVec3(bone.at("translation"), &translation)) {
      okSetError(error, where + ": 'translation' must be three numbers");
      return false;
    }
    glm::quat rotation = makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
    if (!bone.contains("rotation") ||
        !okJsonQuat(bone.at("rotation"), &rotation)) {
      okSetError(error, where + ": 'rotation' must be four numbers x, y, z, w "
                                "of non-zero length");
      return false;
    }
    glm::vec3 scale(1.0f);
    if (bone.contains("scale") &&
        (!okJsonVec3(bone.at("scale"), &scale) || hasZero(scale))) {
      okSetError(error, where + ": 'scale' must be three non-zero numbers");
      return false;
    }
    if (parsed.addBone(name, parent, translation, rotation, scale) < 0) {
      okSetError(error, where + ": the name is used twice");
      return false;
    }
  }
  bones = parsed.bones;
  return true;
}

bool OkSkeleton::save(const std::string &path, std::string *error) const {
  // load() refuses a document without bones, so save() never writes one.
  if (bones.empty()) {
    okSetError(error, path + ": Skeleton has no bones");
    return false;
  }
  return okWriteTextFile(path, toJson(), error);
}

bool OkSkeleton::load(const std::string &path, std::string *error) {
  std::string text;
  if (!okReadTextFile(path, &text, error)) {
    return false;
  }
  std::string problem;
  if (!fromJson(text, &problem)) {
    okSetError(error, path + ": " + problem);
    return false;
  }
  return true;
}
