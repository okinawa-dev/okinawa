// src/okinawa/animation/skeleton.cpp
#include "skeleton.hpp"

#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <vector>

namespace {

  // Below this a quaternion has no direction to normalise to.
  const float MIN_QUAT_LENGTH = 1e-6f;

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
  float length = glm::length(rotation);
  if (length < MIN_QUAT_LENGTH) {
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

// The JSON format arrives in the next task.
std::string OkSkeleton::toJson() const {
  return "";
}

bool OkSkeleton::fromJson(const std::string &text, std::string *error) {
  (void)text;
  if (error != nullptr) {
    *error = "not implemented";
  }
  return false;
}

bool OkSkeleton::save(const std::string &path, std::string *error) const {
  (void)path;
  (void)error;
  return false;
}

bool OkSkeleton::load(const std::string &path, std::string *error) {
  (void)path;
  (void)error;
  return false;
}
