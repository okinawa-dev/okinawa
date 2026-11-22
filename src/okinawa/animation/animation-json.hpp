// src/okinawa/animation/animation-json.hpp
#ifndef OK_ANIMATION_JSON_HPP
#define OK_ANIMATION_JSON_HPP

// Engine-internal: what the skeleton and clip formats share. Included
// only by .cpp files, so nlohmann stays out of every public header.

#include "skeleton.hpp"
#include <fstream>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

inline void okSetError(std::string *error, const std::string &text) {
  if (error != nullptr) {
    *error = text;
  }
}

/** @brief Three numbers into a vector; false for anything else. */
inline bool okJsonVec3(const nlohmann::json &value, glm::vec3 *out) {
  if (!value.is_array() || value.size() != 3) {
    return false;
  }
  for (size_t i = 0; i < 3; i++) {
    if (!value[i].is_number()) {
      return false;
    }
  }
  *out = glm::vec3(value[0].get<float>(), value[1].get<float>(),
                   value[2].get<float>());
  return true;
}

/** @brief Four numbers, x y z w, into a normalised quaternion. */
inline bool okJsonQuat(const nlohmann::json &value, glm::quat *out) {
  if (!value.is_array() || value.size() != 4) {
    return false;
  }
  for (size_t i = 0; i < 4; i++) {
    if (!value[i].is_number()) {
      return false;
    }
  }
  glm::quat q =
      OkSkeleton::makeQuat(value[0].get<float>(), value[1].get<float>(),
                           value[2].get<float>(), value[3].get<float>());
  float length = glm::length(q);
  if (length < 1e-6f) {
    return false;
  }
  *out = q / length;
  return true;
}

inline nlohmann::json okVec3Json(const glm::vec3 &v) {
  nlohmann::json out = nlohmann::json::array();
  out.push_back(v.x);
  out.push_back(v.y);
  out.push_back(v.z);
  return out;
}

inline nlohmann::json okQuatJson(const glm::quat &q) {
  nlohmann::json out = nlohmann::json::array();
  out.push_back(q.x);
  out.push_back(q.y);
  out.push_back(q.z);
  out.push_back(q.w);
  return out;
}

inline bool okReadTextFile(const std::string &path, std::string *out,
                           std::string *error) {
  std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
  if (!in) {
    okSetError(error, "Cannot open '" + path + "'");
    return false;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

inline bool okWriteTextFile(const std::string &path, const std::string &text,
                            std::string *error) {
  std::ofstream file(path.c_str(),
                     std::ios::out | std::ios::binary | std::ios::trunc);
  if (!file) {
    okSetError(error, "Cannot write '" + path + "'");
    return false;
  }
  file << text;
  file.close();
  if (!file) {
    okSetError(error, "Cannot write '" + path + "'");
    return false;
  }
  return true;
}

#endif
