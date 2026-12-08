// src/okinawa/animation/animator.cpp
#include "animator.hpp"

#include <cmath>

namespace {

  /** @brief Time in a clip after `seconds` more, wrapped when looping. */
  float advance(const OkClip *clip, float time, bool loop, float seconds) {
    float next = time + seconds;
    if (clip == nullptr || !loop) {
      return next;
    }
    float duration = clip->getDuration();
    if (duration > 0.0f) {
      next = std::fmod(next, duration);
    }
    return next;
  }

}  // namespace

OkAnimator::OkAnimator() {
  clip       = nullptr;
  time       = 0.0f;
  loop       = false;
  fromClip   = nullptr;
  fromTime   = 0.0f;
  fromLoop   = false;
  frozen     = false;
  fade       = 0.0f;
  fadeLength = 0.0f;
}

void OkAnimator::setSkeleton(const OkSkeleton &newSkeleton) {
  skeleton = newSkeleton;
  stop();
}

const OkSkeleton &OkAnimator::getSkeleton() const {
  return skeleton;
}

bool OkAnimator::play(const OkClip *next, bool looped, float fadeSeconds) {
  if (next == nullptr || next->getFrameCount() == 0) {
    return false;
  }
  if (std::isfinite(fadeSeconds) && fadeSeconds > 0.0f) {
    if (isFading()) {
      // Cut short: fade from what shows now, whatever it was made of.
      OkPose showing;
      if (getPose(&showing)) {
        fromPose = showing;
        frozen   = true;
      }
      fromClip = nullptr;
    } else {
      fromClip = clip;
      fromTime = time;
      fromLoop = loop;
      frozen   = false;
    }
    fade       = 0.0f;
    fadeLength = fadeSeconds;
  } else {
    fromClip   = nullptr;
    frozen     = false;
    fade       = 0.0f;
    fadeLength = 0.0f;
  }
  clip = next;
  time = 0.0f;
  loop = looped;
  return true;
}

void OkAnimator::stop() {
  clip       = nullptr;
  time       = 0.0f;
  loop       = false;
  fromClip   = nullptr;
  frozen     = false;
  fade       = 0.0f;
  fadeLength = 0.0f;
}

void OkAnimator::update(float seconds) {
  if (!std::isfinite(seconds) || seconds < 0.0f) {
    return;
  }
  time = advance(clip, time, loop, seconds);
  if (isFading()) {
    fromTime = advance(fromClip, fromTime, fromLoop, seconds);
    fade += seconds;
    if (fade >= fadeLength) {
      fromClip   = nullptr;
      frozen     = false;
      fade       = 0.0f;
      fadeLength = 0.0f;
    }
  }
}

bool OkAnimator::getPose(OkPose *out) const {
  if (out == nullptr || skeleton.getBoneCount() == 0) {
    return false;
  }
  OkPose now;
  if (clip == nullptr || !clip->sampleFor(skeleton, time, loop, &now)) {
    now = skeleton.restPose();
  }
  if (!isFading()) {
    *out = now;
    return true;
  }
  OkPose from;
  if (frozen) {
    from = fromPose;
  } else if (fromClip == nullptr ||
             !fromClip->sampleFor(skeleton, fromTime, fromLoop, &from)) {
    from = skeleton.restPose();
  }
  if (!OkSkeleton::blend(from, now, fade / fadeLength, out)) {
    *out = now;
  }
  return true;
}

const OkClip *OkAnimator::getClip() const {
  return clip;
}

float OkAnimator::getTime() const {
  return time;
}

bool OkAnimator::getLoop() const {
  return loop;
}

bool OkAnimator::isFinished() const {
  return clip != nullptr && !loop && time >= clip->getDuration();
}

bool OkAnimator::isFading() const {
  return fadeLength > 0.0f;
}
