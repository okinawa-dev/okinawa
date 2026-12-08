// src/okinawa/animation/skeleton.hpp
#ifndef OK_SKELETON_HPP
#define OK_SKELETON_HPP

#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

/**
 * @brief One bone: its name, its parent, and how it stands at rest.
 *
 * The rest transform is the bone's own, relative to its parent: where it
 * sits in the parent's space, how it is turned and how it is scaled.
 * Scale is kept here and not in a pose: an exported armature is often
 * scaled as a whole (a hundred, for a file written in centimetres), and
 * that is part of what the skeleton is, not of how it moves.
 */
struct OkBone {
  std::string name;
  int         parent;  // index of an earlier bone, -1 for a root
  glm::vec3   translation;
  glm::quat   rotation;
  glm::vec3   scale;

  OkBone();
};

/**
 * @brief How every bone of a skeleton stands at one instant: its local
 *        translation and rotation, one entry per bone, in bone order.
 *
 * Translations are there for every bone, not only the root: a rig whose
 * feet hang from the root rather than from the shins moves them by
 * translation, and a pose that could only turn bones could not say
 * where such a foot is.
 */
struct OkPose {
  std::vector<glm::vec3> translations;
  std::vector<glm::quat> rotations;
};

/**
 * @brief A bone hierarchy with a rest pose, and world transforms for any
 *        pose of it.
 *
 * Bones are added parents first, so a bone's index is always greater
 * than its parent's and one pass in index order computes every world
 * transform. A bone's world transform is its parent's times
 * T(translation) * R(rotation) * S(rest scale).
 *
 * Plain data: copyable, no GL, safe to use from a job.
 */
class OkSkeleton {
public:
  /// The newest `okinawa-skeleton` version this build reads and writes.
  static const int FORMAT_VERSION = 1;

  OkSkeleton();

  /**
   * @brief Add a bone after every bone it can hang from.
   *
   * @param parent an existing bone's index, or -1 for a root.
   * @return the new bone's index, or -1 when refused: an empty or
   *         repeated name, a parent that is not an earlier bone, a
   *         translation, rotation or scale that is not finite, a scale
   *         with a zero component, or a rotation of zero length. The
   *         rotation is stored normalised.
   */
  int addBone(const std::string &name, int parent, const glm::vec3 &translation,
              const glm::quat &rotation);
  int addBone(const std::string &name, int parent, const glm::vec3 &translation,
              const glm::quat &rotation, const glm::vec3 &scale);
  void clear();

  int getBoneCount() const;
  /** @brief The bone at `index`; an empty bone when out of range. */
  const OkBone &getBone(int index) const;
  /** @brief The index of the bone with this name, or -1. */
  int findBone(const std::string &name) const;

  /** @brief Every bone at its rest translation and rotation. */
  OkPose restPose() const;

  /**
   * @brief The world transform of every bone in `pose`.
   *
   * "World" is the skeleton's own space: whatever the root bones are
   * placed in. Put an item's transform on top to place it in a scene.
   *
   * @return false, with `out` untouched, when the pose does not have one
   *         translation and one rotation per bone.
   */
  bool worldTransforms(const OkPose &pose, std::vector<glm::mat4> *out) const;

  /** @brief The skeleton as an `okinawa-skeleton` document. */
  std::string toJson() const;
  /**
   * @brief Replace this skeleton with the one an `okinawa-skeleton`
   *        document describes.
   *
   * @return false with a message naming the bone and field at fault;
   *         the skeleton is then unchanged.
   */
  bool fromJson(const std::string &text, std::string *error);
  /** @brief Write toJson() to `path`; false for a skeleton with no bones. */
  bool save(const std::string &path, std::string *error) const;
  bool load(const std::string &path, std::string *error);

  /**
   * @brief A quaternion from its components in x, y, z, w order -- the
   *        order glTF and the JSON formats use.
   *
   * glm's own constructor takes w first; building every quaternion here
   * keeps the two orders from being mixed up.
   */
  static glm::quat makeQuat(float x, float y, float z, float w);
  /**
   * @brief Two poses of one skeleton mixed: `weight` 0 is `from`, 1 is
   *        `to` (held at those ends outside them). Translations move in
   *        a straight line, rotations along the shorter arc.
   * @return false, with `out` untouched, when the poses are not of the
   *         same number of bones or `out` is null.
   */
  static bool blend(const OkPose &from, const OkPose &to, float weight,
                    OkPose *out);
  /** @brief T * R * S. */
  static glm::mat4 compose(const glm::vec3 &translation,
                           const glm::quat &rotation, const glm::vec3 &scale);
  /**
   * @brief Split an affine matrix into translation, rotation and scale.
   *
   * Shear is dropped. A mirrored matrix comes back with a negative x
   * scale.
   */
  static void decompose(const glm::mat4 &matrix, glm::vec3 *translation,
                        glm::quat *rotation, glm::vec3 *scale);

private:
  std::vector<OkBone> bones;
  OkBone              noBone;
};

#endif
