// src/okinawa/animation/clip.hpp
#ifndef OK_CLIP_HPP
#define OK_CLIP_HPP

#include "skeleton.hpp"
#include <glm/ext/vector_float3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

/**
 * @brief An animation as a list of frames: per frame, where the root is
 *        and how every named bone is turned.
 *
 * Bones are named, not numbered, so a clip can be put on any skeleton
 * that has bones of those names (sampleFor). The first named bone is the
 * root: it receives the frame's translation as well as its rotation.
 *
 * Time runs at `fps` frames a second. A clip that loops goes from its
 * last frame back to its first in one more frame, so it lasts
 * frameCount / fps; one that does not loop lasts (frameCount - 1) / fps
 * and holds its first and last frames outside that.
 *
 * Plain data, no GL: safe to build, sample and save from a job.
 */
class OkClip {
public:
  struct Frame {
    glm::vec3              root;
    std::vector<glm::quat> rotations;  // one per bone name, in order
    Frame();
  };

  /// The newest `okinawa-clip` version this build reads and writes.
  static const int FORMAT_VERSION = 1;

  OkClip();

  /** @brief Which bones the rotations are for. Drops every frame. */
  void setBoneNames(const std::vector<std::string> &names);
  const std::vector<std::string> &getBoneNames() const;
  /** @brief Frames a second; zero, negative and non-finite are ignored. */
  void  setFps(float framesPerSecond);
  float getFps() const;
  void  setLoop(bool on);
  bool  getLoop() const;

  /**
   * @brief Append a frame; false unless there is one rotation a bone, the
   *        root is finite and every rotation is finite and of non-zero
   *        length. Rotations are stored normalised.
   */
  bool addFrame(const glm::vec3 &root, const std::vector<glm::quat> &rotations);
  int  getFrameCount() const;
  /** @brief A frame; an empty one when out of range. */
  const Frame &getFrame(int index) const;
  float        getDuration() const;
  void         clear();

  /**
   * @brief The clip at a time: the root interpolated linearly, every
   *        rotation by the shortest spherical path.
   * @return false when the clip has no frames.
   */
  bool sample(float time, Frame *out) const;
  /**
   * @brief The clip at a time, as a pose of `skeleton`: the skeleton's
   *        rest pose with every bone the clip names replaced. Bones
   *        the skeleton lacks are skipped; when that is the clip's root
   *        (its first bone), the root translation is dropped and every
   *        bone keeps its rest translation.
   * @return false when the clip has no frames.
   */
  bool sampleFor(const OkSkeleton &skeleton, float time, OkPose *out) const;

  /** @brief The clip as an `okinawa-clip` document. */
  std::string toJson() const;
  /** @brief Replace this clip; false with a message, clip unchanged. */
  bool fromJson(const std::string &text, std::string *error);
  /** @brief Write toJson() to `path`; false for a clip with no bones. */
  bool save(const std::string &path, std::string *error) const;
  bool load(const std::string &path, std::string *error);

private:
  std::vector<std::string> boneNames;
  std::vector<Frame>       frames;
  float                    fps;
  bool                     loop;
  Frame                    noFrame;
};

#endif
