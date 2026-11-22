// src/okinawa/animation/clip.cpp
#include "clip.hpp"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace {

  // What a clip plays at until told otherwise: a common rate for sprite
  // animation.
  const float DEFAULT_FPS = 12.0f;

}  // namespace

const int OkClip::FORMAT_VERSION;

OkClip::Frame::Frame() {
  root = glm::vec3(0.0f);
}

OkClip::OkClip() {
  fps  = DEFAULT_FPS;
  loop = false;
}

void OkClip::setBoneNames(const std::vector<std::string> &names) {
  boneNames = names;
  frames.clear();
}

const std::vector<std::string> &OkClip::getBoneNames() const {
  return boneNames;
}

void OkClip::setFps(float framesPerSecond) {
  if (std::isfinite(framesPerSecond) && framesPerSecond > 0.0f) {
    fps = framesPerSecond;
  }
}

float OkClip::getFps() const {
  return fps;
}

void OkClip::setLoop(bool on) {
  loop = on;
}

bool OkClip::getLoop() const {
  return loop;
}

bool OkClip::addFrame(const glm::vec3              &root,
                      const std::vector<glm::quat> &rotations) {
  if (boneNames.empty() || rotations.size() != boneNames.size()) {
    return false;
  }
  Frame frame;
  frame.root = root;
  for (size_t i = 0; i < rotations.size(); i++) {
    frame.rotations.push_back(glm::normalize(rotations[i]));
  }
  frames.push_back(frame);
  return true;
}

int OkClip::getFrameCount() const {
  return static_cast<int>(frames.size());
}

const OkClip::Frame &OkClip::getFrame(int index) const {
  if (index < 0 || index >= static_cast<int>(frames.size())) {
    return noFrame;
  }
  return frames[static_cast<size_t>(index)];
}

float OkClip::getDuration() const {
  if (frames.empty()) {
    return 0.0f;
  }
  float count = static_cast<float>(frames.size());
  return loop ? count / fps : (count - 1.0f) / fps;
}

void OkClip::clear() {
  boneNames.clear();
  frames.clear();
  fps  = DEFAULT_FPS;
  loop = false;
}

bool OkClip::sample(float time, Frame *out) const {
  if (frames.empty() || out == nullptr) {
    return false;
  }
  size_t count = frames.size();
  if (count == 1 || !std::isfinite(time)) {
    *out = frames[0];
    return true;
  }
  float  position = time * fps;
  size_t first    = 0;
  size_t second   = 0;
  float  along    = 0.0f;
  if (loop) {
    float span = static_cast<float>(count);
    position   = std::fmod(position, span);
    if (position < 0.0f) {
      position += span;
    }
    first = static_cast<size_t>(std::floor(position));
    if (first >= count) {
      // A tiny negative time wraps to exactly `span` in floats.
      first    = 0;
      position = 0.0f;
    }
    second = (first + 1) % count;
    along  = position - static_cast<float>(first);
  } else {
    float last = static_cast<float>(count - 1);
    position   = std::min(std::max(position, 0.0f), last);
    first      = static_cast<size_t>(std::floor(position));
    if (first >= count - 1) {
      *out = frames[count - 1];
      return true;
    }
    second = first + 1;
    along  = position - static_cast<float>(first);
  }
  const Frame &from = frames[first];
  const Frame &to   = frames[second];
  out->root         = glm::mix(from.root, to.root, along);
  out->rotations.resize(from.rotations.size());
  for (size_t i = 0; i < from.rotations.size(); i++) {
    // glm::slerp takes the shorter arc (it flips one end when the two
    // are more than half a turn apart); glm::mix would not.
    out->rotations[i] =
        glm::normalize(glm::slerp(from.rotations[i], to.rotations[i], along));
  }
  return true;
}

bool OkClip::sampleFor(const OkSkeleton &skeleton, float time,
                       OkPose *out) const {
  Frame frame;
  if (out == nullptr || !sample(time, &frame)) {
    return false;
  }
  *out = skeleton.restPose();
  for (size_t k = 0; k < boneNames.size(); k++) {
    int bone = skeleton.findBone(boneNames[k]);
    if (bone < 0) {
      continue;
    }
    out->rotations[static_cast<size_t>(bone)] = frame.rotations[k];
    if (k == 0) {
      out->translations[static_cast<size_t>(bone)] = frame.root;
    }
  }
  return true;
}

// The JSON format arrives in the next task.
std::string OkClip::toJson() const {
  return "";
}

bool OkClip::fromJson(const std::string &text, std::string *error) {
  (void)text;
  if (error != nullptr) {
    *error = "not implemented";
  }
  return false;
}

bool OkClip::save(const std::string &path, std::string *error) const {
  (void)path;
  (void)error;
  return false;
}

bool OkClip::load(const std::string &path, std::string *error) {
  (void)path;
  (void)error;
  return false;
}
