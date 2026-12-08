// src/okinawa/animation/animator.hpp
#ifndef OK_ANIMATOR_HPP
#define OK_ANIMATOR_HPP

#include "clip.hpp"
#include "skeleton.hpp"

/**
 * @brief Plays clips on a skeleton, one at a time, with a crossfade from
 *        each to the next.
 *
 * play() starts a clip, looped or held at its end; update() moves time
 * on; getPose() is the pose to hand to OkSkinnedItem::setPose(). With a
 * fade, the clip that was playing keeps playing under the new one and
 * the pose goes from it to the new one in a straight line over the fade
 * (OkSkeleton::blend). A clip started in the middle of a fade fades from
 * the pose showing at that moment, so nothing jumps.
 *
 * The clips are not owned: each must outlive its playing (and its fade
 * out). The skeleton is copied. Plain data, no GL.
 */
class OkAnimator {
public:
  OkAnimator();

  /** @brief The skeleton the clips are put on; stops what was playing. */
  void              setSkeleton(const OkSkeleton &newSkeleton);
  const OkSkeleton &getSkeleton() const;

  /**
   * @brief Start `clip` from its beginning.
   *
   * @param loop        go round (OkClip::sampleFor's loop), or hold the
   *                    last frame once past the clip's duration.
   * @param fadeSeconds how long the pose takes to go from what was
   *                    showing to the new clip; 0 (or less) cuts.
   * @return false, changing nothing, for a null clip or one without
   *         frames.
   */
  bool play(const OkClip *clip, bool loop, float fadeSeconds);
  /** @brief Stop playing: the pose is the skeleton's rest pose. */
  void stop();
  /** @brief Move time on; a negative or non-finite step is ignored. */
  void update(float seconds);

  /**
   * @brief The pose now: the clip at its time, blended with what it is
   *        fading from; the rest pose when nothing plays.
   * @return false when there is no skeleton (no bones) or `out` is null.
   */
  bool getPose(OkPose *out) const;

  /** @brief The clip playing, or null. */
  const OkClip *getClip() const;
  /** @brief Seconds into the clip (wrapped round when it loops). */
  float getTime() const;
  bool  getLoop() const;
  /** @brief A held clip past its duration. */
  bool isFinished() const;
  bool isFading() const;

private:
  OkSkeleton    skeleton;
  const OkClip *clip;
  float         time;
  bool          loop;
  // What the pose is fading from: a clip still playing, or a pose caught
  // when a fade was cut short (frozen); with neither, the rest pose.
  const OkClip *fromClip;
  float         fromTime;
  bool          fromLoop;
  bool          frozen;
  OkPose        fromPose;
  float         fade;
  float         fadeLength;
};

#endif
