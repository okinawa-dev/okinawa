// src/okinawa/animation/clip.cpp
#include "clip.hpp"
#include "animation-json.hpp"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <utility>
#include <vector>

namespace {

  // What a clip plays at until told otherwise: a common rate for sprite
  // animation.
  const float DEFAULT_FPS = 12.0f;

  const char *const CLIP_FORMAT = "okinawa-clip";

  // Below this a quaternion has no direction to normalise to.
  const float MIN_QUAT_LENGTH = 1e-6f;

  bool isFinite(const glm::vec3 &v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }

  /** @brief Every rotation normalised into `out`; false for a bad one. */
  bool normalised(const std::vector<glm::quat> &rotations,
                  std::vector<glm::quat>       *out) {
    out->clear();
    for (size_t i = 0; i < rotations.size(); i++) {
      float length = glm::length(rotations[i]);
      if (!std::isfinite(length) || length < MIN_QUAT_LENGTH) {
        return false;
      }
      out->push_back(rotations[i] / length);
    }
    return true;
  }

}  // namespace

const int OkClip::FORMAT_VERSION;

OkClip::Frame::Frame() {
  root = glm::vec3(0.0f);
}

OkClip::OkClip() {
  fps        = DEFAULT_FPS;
  loop       = false;
  translated = false;
}

void OkClip::setBoneNames(const std::vector<std::string> &names) {
  boneNames = names;
  frames.clear();
  translated = false;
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
  if (!isFinite(root) || (translated && !frames.empty())) {
    return false;
  }
  Frame frame;
  frame.root = root;
  if (!normalised(rotations, &frame.rotations)) {
    return false;
  }
  frames.push_back(frame);
  translated = false;
  return true;
}

bool OkClip::addFrame(const std::vector<glm::vec3> &translations,
                      const std::vector<glm::quat> &rotations) {
  if (boneNames.empty() || rotations.size() != boneNames.size() ||
      translations.size() != boneNames.size()) {
    return false;
  }
  if (!translated && !frames.empty()) {
    return false;
  }
  for (size_t i = 0; i < translations.size(); i++) {
    if (!isFinite(translations[i])) {
      return false;
    }
  }
  Frame frame;
  frame.root         = translations[0];
  frame.translations = translations;
  if (!normalised(rotations, &frame.rotations)) {
    return false;
  }
  frames.push_back(frame);
  translated = true;
  return true;
}

bool OkClip::hasTranslations() const {
  return translated && !frames.empty();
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
  translated = false;
  fps        = DEFAULT_FPS;
  loop       = false;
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
  // In double: a huge float time times fps overflows a float, and
  // fmod of infinity is NaN, which no cast to an index survives.
  double position = static_cast<double>(time) * static_cast<double>(fps);
  if (!std::isfinite(position)) {
    *out = frames[0];
    return true;
  }
  size_t first  = 0;
  size_t second = 0;
  float  along  = 0.0f;
  if (loop) {
    double span = static_cast<double>(count);
    position    = std::fmod(position, span);
    if (position < 0.0) {
      position += span;
    }
    first = static_cast<size_t>(std::floor(position));
    if (first >= count) {
      // A tiny negative time can wrap to exactly `span`.
      first    = 0;
      position = 0.0;
    }
    second = (first + 1) % count;
    along  = static_cast<float>(position - static_cast<double>(first));
  } else {
    double last = static_cast<double>(count - 1);
    position    = std::min(std::max(position, 0.0), last);
    first       = static_cast<size_t>(std::floor(position));
    if (first >= count - 1) {
      *out = frames[count - 1];
      return true;
    }
    second = first + 1;
    along  = static_cast<float>(position - static_cast<double>(first));
  }
  const Frame &from = frames[first];
  const Frame &to   = frames[second];
  out->root         = glm::mix(from.root, to.root, along);
  out->translations.resize(from.translations.size());
  for (size_t i = 0; i < from.translations.size(); i++) {
    out->translations[i] =
        glm::mix(from.translations[i], to.translations[i], along);
  }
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
  poseOf(skeleton, frame, out);
  return true;
}

bool OkClip::sampleFor(const OkSkeleton &skeleton, float time, bool looped,
                       OkPose *out) const {
  if (out == nullptr || frames.empty()) {
    return false;
  }
  double at       = std::isfinite(time) ? static_cast<double>(time) : 0.0;
  double duration = static_cast<double>(getDuration());
  if (looped) {
    // A looping clip wraps by itself; one that does not is wrapped here.
    if (!loop && duration > 0.0) {
      at = std::fmod(at, duration);
      if (at < 0.0) {
        at += duration;
      }
    }
  } else if (loop) {
    // A clip that does not loop holds by itself; one that does would go
    // from its last frame back to its first, so it is held here.
    if (at >= duration) {
      poseOf(skeleton, frames[frames.size() - 1], out);
      return true;
    }
    at = std::max(at, 0.0);
  }
  return sampleFor(skeleton, static_cast<float>(at), out);
}

void OkClip::poseOf(const OkSkeleton &skeleton, const Frame &frame,
                    OkPose *out) const {
  *out = skeleton.restPose();
  for (size_t k = 0; k < boneNames.size(); k++) {
    int bone = skeleton.findBone(boneNames[k]);
    if (bone < 0) {
      continue;
    }
    out->rotations[static_cast<size_t>(bone)] = frame.rotations[k];
    if (k < frame.translations.size()) {
      out->translations[static_cast<size_t>(bone)] = frame.translations[k];
    } else if (k == 0) {
      out->translations[static_cast<size_t>(bone)] = frame.root;
    }
  }
}

std::string OkClip::toJson() const {
  nlohmann::json doc;
  // Version 1 for what version 1 can say, so older readers still read it.
  int version          = hasTranslations() ? FORMAT_VERSION : 1;
  int frameCount       = static_cast<int>(frames.size());
  doc["format"]        = CLIP_FORMAT;
  doc["version"]       = version;
  doc["fps"]           = fps;
  doc["loop"]          = loop;
  doc["frameCount"]    = frameCount;
  nlohmann::json names = nlohmann::json::array();
  for (size_t i = 0; i < boneNames.size(); i++) {
    names.push_back(boneNames[i]);
  }
  doc["bones"]        = names;
  nlohmann::json list = nlohmann::json::array();
  for (size_t f = 0; f < frames.size(); f++) {
    nlohmann::json frame;
    frame["root"]            = okVec3Json(frames[f].root);
    nlohmann::json rotations = nlohmann::json::array();
    for (size_t r = 0; r < frames[f].rotations.size(); r++) {
      rotations.push_back(okQuatJson(frames[f].rotations[r]));
    }
    frame["rotations"] = rotations;
    if (!frames[f].translations.empty()) {
      nlohmann::json translations = nlohmann::json::array();
      for (size_t t = 0; t < frames[f].translations.size(); t++) {
        translations.push_back(okVec3Json(frames[f].translations[t]));
      }
      frame["translations"] = translations;
    }
    list.push_back(frame);
  }
  doc["frames"] = list;
  return doc.dump(2);
}

bool OkClip::fromJson(const std::string &text, std::string *error) {
  nlohmann::json doc;
  try {
    doc = nlohmann::json::parse(text);
  } catch (const nlohmann::json::exception &e) {
    okSetError(error, std::string("Not JSON: ") + e.what());
    return false;
  }
  if (!doc.is_object() || !doc.contains("format") ||
      !doc["format"].is_string() ||
      doc["format"].get<std::string>() != CLIP_FORMAT) {
    okSetError(error, "Not an okinawa-clip document");
    return false;
  }
  int version = 0;
  if (!doc.contains("version") || !okJsonInt(doc["version"], &version) ||
      version < 1 || version > FORMAT_VERSION) {
    okSetError(error, "Unsupported okinawa-clip version");
    return false;
  }
  float rate = 0.0f;
  if (!doc.contains("fps") || !okJsonFloat(doc["fps"], &rate) ||
      !(rate > 0.0f)) {
    okSetError(error, "'fps' must be a number above zero");
    return false;
  }
  if (!doc.contains("loop") || !doc["loop"].is_boolean()) {
    okSetError(error, "'loop' must be true or false");
    return false;
  }
  if (!doc.contains("bones") || !doc["bones"].is_array() ||
      doc["bones"].empty()) {
    okSetError(error, "'bones' must be a list of bone names");
    return false;
  }
  std::vector<std::string> names;
  const nlohmann::json    &bones = doc["bones"];
  for (size_t i = 0; i < bones.size(); i++) {
    if (!bones[i].is_string() || bones[i].get<std::string>().empty()) {
      okSetError(error, "bone " + std::to_string(i) +
                            ": a bone name must be a non-empty string");
      return false;
    }
    std::string name = bones[i].get<std::string>();
    if (std::find(names.begin(), names.end(), name) != names.end()) {
      okSetError(error, "bone '" + name + "' is named twice");
      return false;
    }
    names.push_back(name);
  }
  if (!doc.contains("frames") || !doc["frames"].is_array()) {
    okSetError(error, "'frames' must be a list");
    return false;
  }
  const nlohmann::json &list       = doc["frames"];
  int                   frameCount = 0;
  if (doc.contains("frameCount") &&
      (!okJsonInt(doc["frameCount"], &frameCount) ||
       frameCount != static_cast<int>(list.size()))) {
    okSetError(error, "'frameCount' does not match the " +
                          std::to_string(list.size()) + " frames listed");
    return false;
  }
  OkClip parsed;
  parsed.setBoneNames(names);
  parsed.setFps(rate);
  parsed.setLoop(doc["loop"].get<bool>());
  // Frames that place every bone (version 2) carry 'translations'; the
  // first frame says which kind the clip is, and every other follows.
  bool moves =
      !list.empty() && list[0].is_object() && list[0].contains("translations");
  for (size_t f = 0; f < list.size(); f++) {
    const nlohmann::json  &frame = list[f];
    std::string            where = "frame " + std::to_string(f);
    glm::vec3              root(0.0f);
    std::vector<glm::vec3> translations;
    if (moves) {
      if (!frame.is_object() || !frame.contains("translations") ||
          !frame.at("translations").is_array() ||
          frame.at("translations").size() != names.size()) {
        okSetError(error, where +
                              ": 'translations' must hold one translation "
                              "for each of the " +
                              std::to_string(names.size()) + " bones");
        return false;
      }
      for (size_t t = 0; t < names.size(); t++) {
        glm::vec3 at(0.0f);
        if (!okJsonVec3(frame.at("translations")[t], &at)) {
          okSetError(error, where + ", bone '" + names[t] +
                                "': a translation is three numbers");
          return false;
        }
        translations.push_back(at);
      }
    } else if (frame.is_object() && frame.contains("translations")) {
      okSetError(error, where + ": 'translations' in a clip whose first frame "
                                "has none");
      return false;
    }
    if (!frame.is_object() || (!moves && !frame.contains("root")) ||
        (frame.contains("root") && !okJsonVec3(frame.at("root"), &root))) {
      okSetError(error, where + ": 'root' must be three numbers");
      return false;
    }
    if (!frame.contains("rotations") || !frame.at("rotations").is_array() ||
        frame.at("rotations").size() != names.size()) {
      okSetError(error, where +
                            ": 'rotations' must hold one rotation for "
                            "each of the " +
                            std::to_string(names.size()) + " bones");
      return false;
    }
    std::vector<glm::quat> rotations;
    for (size_t r = 0; r < names.size(); r++) {
      glm::quat q = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
      if (!okJsonQuat(frame.at("rotations")[r], &q)) {
        okSetError(error, where + ", bone '" + names[r] +
                              "': a rotation is four numbers x, y, z, w");
        return false;
      }
      rotations.push_back(q);
    }
    bool added = moves ? parsed.addFrame(translations, rotations)
                       : parsed.addFrame(root, rotations);
    if (!added) {
      okSetError(error, where + ": refused");
      return false;
    }
  }
  *this = std::move(parsed);
  return true;
}

bool OkClip::save(const std::string &path, std::string *error) const {
  // fromJson() refuses a document without bones, so save() never writes one.
  if (boneNames.empty()) {
    okSetError(error, path + ": Clip has no bones");
    return false;
  }
  return okWriteTextFile(path, toJson(), error);
}

bool OkClip::load(const std::string &path, std::string *error) {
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
