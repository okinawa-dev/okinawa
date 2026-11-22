#include "rotation.hpp"
#include "math/point.hpp"
#include <cmath>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <string>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <sstream>

/**
 * @brief Default constructor initializes rotation to identity.
 * The rotation matrix is set to the identity matrix and angles are set to zero.
 */// How close to straight up or down counts as vertical, where roll
// stops meaning anything.
static const float kVerticalEpsilon = 0.001f;

OkRotation::OkRotation() {
  matrix = glm::mat4(1.0f);
  angles = glm::vec3(0.0f);
}

/**
 * @brief Constructor to initialize rotation with specified angles.
 * @param pitch Rotation around X axis in radians.
 * @param yaw   Rotation around Y axis in radians.
 * @param roll  Rotation around Z axis in radians.
 */
OkRotation::OkRotation(float pitch, float yaw, float roll) {
  angles = glm::vec3(pitch, yaw, roll);
  _updateMatrix();
}

/**
 * @brief Update the rotation matrix based on the current angles.
 * This function computes the rotation matrix using the ZYX order of
 * rotations (yaw, pitch, roll).
 */
void OkRotation::_updateMatrix() {
  // Reset matrix to identity
  matrix = glm::mat4(1.0f);

  // Get angles for readability
  float pitch = angles.x;  // X rotation (looking up/down)
  float yaw   = angles.y;  // Y rotation (looking left/right)
  float roll  = angles.z;  // Z rotation (tilting head)

  // Precompute trigonometric values
  float cp = std::cos(pitch);
  float sp = std::sin(pitch);
  float cy = std::cos(yaw);
  float sy = std::sin(yaw);
  float cr = std::cos(roll);
  float sr = std::sin(roll);

  // Build rotation matrix - YXZ order (yaw -> pitch -> roll)
  matrix[0][0] = cy * cr + sy * sp * sr;
  matrix[0][1] = cp * sr;
  matrix[0][2] = -sy * cr + cy * sp * sr;
  matrix[0][3] = 0.0f;

  matrix[1][0] = -cy * sr + sy * sp * cr;
  matrix[1][1] = cp * cr;
  matrix[1][2] = sy * sr + cy * sp * cr;
  matrix[1][3] = 0.0f;

  matrix[2][0] = sy * cp;
  matrix[2][1] = -sp;
  matrix[2][2] = cy * cp;
  matrix[2][3] = 0.0f;

  matrix[3][0] = 0.0f;
  matrix[3][1] = 0.0f;
  matrix[3][2] = 0.0f;
  matrix[3][3] = 1.0f;
}

/**
 * @brief Rotate the object by specified angles.
 * @param dx Rotation around X axis in radians.
 * @param dy Rotation around Y axis in radians.
 * @param dz Rotation around Z axis in radians.
 */
void OkRotation::rotate(float dx, float dy, float dz) {
  angles.x += dx;
  angles.y += dy;
  angles.z += dz;
  _updateMatrix();
}

/**
 * @brief Set the rotation angles.
 * @param x Rotation around X axis in radians.
 * @param y Rotation around Y axis in radians.
 * @param z Rotation around Z axis in radians.
 */
void OkRotation::setRotation(float x, float y, float z) {
  angles = glm::vec3(x, y, z);
  _updateMatrix();
}

/**
 * @brief Transform a point using the rotation matrix.
 * @param point The point to transform.
 * @return The transformed point.
 */
OkPoint OkRotation::transformPoint(const OkPoint &point) const {
  glm::vec4 temp = matrix * glm::vec4(point.x(), point.y(), point.z(), 1.0f);
  return OkPoint(temp.x, temp.y, temp.z);
}

/**
 * @brief Combine this rotation with another rotation.
 * @param other The rotation to combine with.
 * @return A new rotation that represents both rotations applied in sequence.
 * @note The resulting rotation is equivalent to applying this rotation first,
 *       then applying the other rotation.
 */
OkRotation OkRotation::combine(const OkRotation &other) const {
  // The matrices multiply; the angles are read back from the product.
  return fromMatrix(other.matrix * matrix);
}

OkRotation OkRotation::fromMatrix(const glm::mat4 &rotation) {
  glm::vec3 forward =
      glm::normalize(glm::vec3(rotation[2][0], rotation[2][1], rotation[2][2]));
  glm::vec3 up =
      glm::normalize(glm::vec3(rotation[1][0], rotation[1][1], rotation[1][2]));

  // Pitch and yaw from where forward points (column 2 is
  // (sy * cp, -sp, cy * cp)).
  float pitch = -std::asin(glm::clamp(forward.y, -1.0f, 1.0f));
  float yaw   = std::atan2(forward.x, forward.z);
  float cp    = std::cos(pitch);
  float sp    = std::sin(pitch);
  float cy    = std::cos(yaw);
  float sy    = std::sin(yaw);

  // Up with no roll is column 1 at roll 0; roll r turns it about
  // forward into cos(r) * noRollUp + sin(r) * cross(forward, noRollUp).
  glm::vec3 noRollUp = glm::normalize(glm::vec3(sy * sp, cp, cy * sp));
  glm::vec3 right    = glm::cross(forward, noRollUp);
  float     roll     = std::atan2(glm::dot(up, right), glm::dot(up, noRollUp));

  return OkRotation(pitch, yaw, roll);
}

/**
 * @brief Equality operator to compare two rotations.
 * @param other The other rotation to compare with.
 * @return True if the rotations are equal, false otherwise.
 */
bool OkRotation::operator==(const OkRotation &other) const {
  return angles == other.angles;
}

/**
 * @brief Convert the rotation to a string representation.
 * @return A string representation of the rotation.
 */
std::string OkRotation::toString() const {
  std::stringstream ss;
  ss << "(" << angles.x << ", " << angles.y << ", " << angles.z << ")";
  return ss.str();
}

/**
 * @brief Get the forward vector based on the rotation.
 * @return The forward vector as an OkPoint.
 * @note The forward vector is calculated using the angles of the rotation.
 */
OkPoint OkRotation::getForwardVector() const {
  // Forward vector = (-sin(yaw)cos(pitch), sin(pitch), -cos(yaw)cos(pitch))
  // (negative X and Z so the default orientation, yaw=pitch=0, looks down -Z)
  float pitch = angles.x;
  float yaw   = angles.y;
  float cp    = std::cos(pitch);
  float sp    = std::sin(pitch);
  float cy    = std::cos(yaw);
  float sy    = std::sin(yaw);

  return OkPoint(-sy * cp, sp, -cy * cp);
}

/**
 * @brief Get the right vector based on the rotation.
 * @return The right vector as an OkPoint.
 * @note The right vector is calculated using the yaw angle of the rotation.
 */
OkPoint OkRotation::getRightVector() const {
  // Right vector = (cos(yaw), 0, -sin(yaw))
  float yaw = angles.y;
  float cy  = std::cos(yaw);
  float sy  = std::sin(yaw);

  return OkPoint(cy, 0.0f, -sy);
}

/**
 * @brief Get the up vector based on the rotation.
 * @return The up vector as an OkPoint.
 * @note The up vector is calculated as the cross product of the right and
 *       forward vectors.
 */
OkPoint OkRotation::getUpVector() const {
  // We can calculate the up vector as the cross product of right and forward
  // Up = Right × Forward
  return getRightVector().cross(getForwardVector());
}

/**
 * @brief Get the pitch angle of the rotation.
 * @return The pitch angle in radians.
 * @note Pitch is the rotation around the X axis (looking up/down).
 */
float OkRotation::getPitch() const {
  return angles.x;
}

/**
 * @brief Get the yaw angle of the rotation.
 * @return The yaw angle in radians.
 * @note Yaw is the rotation around the Y axis (left/right).
 */
float OkRotation::getYaw() const {
  return angles.y;
}

/**
 * @brief Get the roll angle of the rotation.
 * @return The roll angle in radians.
 * @note Roll is the rotation around the Z axis (tilting head).
 */
float OkRotation::getRoll() const {
  // Return 0 for vertical orientations where roll is undefined
  if (std::abs(std::abs(angles.x) - glm::half_pi<float>()) < kVerticalEpsilon) {
    return 0.0f;
  }

  return angles.z;
}
