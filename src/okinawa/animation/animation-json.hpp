// src/okinawa/animation/animation-json.hpp
#ifndef OK_ANIMATION_JSON_HPP
#define OK_ANIMATION_JSON_HPP

// Engine-internal: what the skeleton and clip formats share. Included
// only by .cpp files, so nlohmann stays out of every public header.

#include "skeleton.hpp"
#include <climits>
#include <cmath>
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

/**
 * @brief The number in `value` as a float; false when it is not a number
 *        or does not stay finite as a float (1e300 becomes infinity).
 */
inline bool okJsonFloat(const nlohmann::json &value, float *out) {
  if (!value.is_number()) {
    return false;
  }
  float number = value.get<float>();
  if (!std::isfinite(number)) {
    return false;
  }
  *out = number;
  return true;
}

/**
 * @brief An integer that fits an int; false for a float, a string or an
 *        integer outside int range (which get<int>() would truncate).
 */
inline bool okJsonInt(const nlohmann::json &value, int *out) {
  if (value.is_number_unsigned()) {
    unsigned long long number = value.get<unsigned long long>();
    if (number > static_cast<unsigned long long>(INT_MAX)) {
      return false;
    }
    *out = static_cast<int>(number);
    return true;
  }
  if (!value.is_number_integer()) {
    return false;
  }
  long long number = value.get<long long>();
  if (number < static_cast<long long>(INT_MIN) ||
      number > static_cast<long long>(INT_MAX)) {
    return false;
  }
  *out = static_cast<int>(number);
  return true;
}

/** @brief Three finite numbers into a vector; false for anything else. */
inline bool okJsonVec3(const nlohmann::json &value, glm::vec3 *out) {
  if (!value.is_array() || value.size() != 3) {
    return false;
  }
  float numbers[3] = {0.0f, 0.0f, 0.0f};
  for (size_t i = 0; i < 3; i++) {
    if (!okJsonFloat(value[i], &numbers[i])) {
      return false;
    }
  }
  *out = glm::vec3(numbers[0], numbers[1], numbers[2]);
  return true;
}

/** @brief Four finite numbers, x y z w, into a normalised quaternion. */
inline bool okJsonQuat(const nlohmann::json &value, glm::quat *out) {
  if (!value.is_array() || value.size() != 4) {
    return false;
  }
  float numbers[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  for (size_t i = 0; i < 4; i++) {
    if (!okJsonFloat(value[i], &numbers[i])) {
      return false;
    }
  }
  glm::quat q =
      OkSkeleton::makeQuat(numbers[0], numbers[1], numbers[2], numbers[3]);
  float length = glm::length(q);
  if (!std::isfinite(length) || length < 1e-6f) {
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
