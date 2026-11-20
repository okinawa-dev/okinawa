// src/okinawa/mcp/mcp-tools.cpp
#include "mcp-tools.hpp"

#include "mcp-image.hpp"
#include "mcp-internal.hpp"

#include <nlohmann/json.hpp>

using nlohmann::json;

// ---------------------------------------------------------------------------
// OkMcpArgs
// ---------------------------------------------------------------------------

struct OkMcpArgs::Impl {
  json value;
};

OkMcpArgs::OkMcpArgs(const std::string &jsonText) {
  _impl = new Impl();
  if (!jsonText.empty()) {
    _impl->value = json::parse(jsonText, nullptr, false);
  }
  if (_impl->value.is_discarded() || !_impl->value.is_object()) {
    _impl->value = json::object();
  }
}

OkMcpArgs::OkMcpArgs(const OkMcpArgs &other) {
  _impl        = new Impl();
  _impl->value = other._impl->value;
}

OkMcpArgs &OkMcpArgs::operator=(const OkMcpArgs &other) {
  if (this != &other) {
    _impl->value = other._impl->value;
  }
  return *this;
}

OkMcpArgs::~OkMcpArgs() {
  delete _impl;
}

bool OkMcpArgs::has(const std::string &key) const {
  return _impl->value.contains(key);
}

std::string OkMcpArgs::getString(const std::string &key,
                                 const std::string &fallback) const {
  if (!has(key) || !_impl->value[key].is_string()) {
    return fallback;
  }
  return _impl->value[key].get<std::string>();
}

double OkMcpArgs::getNumber(const std::string &key, double fallback) const {
  if (!has(key) || !_impl->value[key].is_number()) {
    return fallback;
  }
  return _impl->value[key].get<double>();
}

int OkMcpArgs::getInt(const std::string &key, int fallback) const {
  if (!has(key) || !_impl->value[key].is_number()) {
    return fallback;
  }
  return static_cast<int>(_impl->value[key].get<double>());
}

bool OkMcpArgs::getBool(const std::string &key, bool fallback) const {
  if (!has(key) || !_impl->value[key].is_boolean()) {
    return fallback;
  }
  return _impl->value[key].get<bool>();
}

std::vector<std::string> OkMcpArgs::getStringList(
    const std::string &key) const {
  std::vector<std::string> out;
  if (!has(key) || !_impl->value[key].is_array()) {
    return out;
  }
  const json &list = _impl->value[key];
  for (size_t i = 0; i < list.size(); i++) {
    if (list[i].is_string()) {
      out.push_back(list[i].get<std::string>());
    }
  }
  return out;
}

std::string OkMcpArgs::getJson(const std::string &key) const {
  if (!has(key)) {
    return "";
  }
  return _impl->value[key].dump();
}

std::string OkMcpArgs::text() const {
  return _impl->value.dump();
}

// ---------------------------------------------------------------------------
// OkMcpResult
// ---------------------------------------------------------------------------

OkMcpResult::OkMcpResult() {
  error = false;
}

void OkMcpResult::addText(const std::string &text) {
  Part p;
  p.image = false;
  p.data  = text;
  parts.push_back(p);
}

void OkMcpResult::addJson(const std::string &jsonText) {
  json parsed = json::parse(jsonText, nullptr, false);
  addText(parsed.is_discarded() ? jsonText : parsed.dump());
}

void OkMcpResult::addPng(const std::vector<unsigned char> &png) {
  Part p;
  p.image = true;
  p.data  = OkMcpImage::base64(png);
  parts.push_back(p);
}

void OkMcpResult::addImageRgba(const std::vector<unsigned char> &rgba,
                               int width, int height) {
  std::vector<unsigned char> png;
  if (!OkMcpImage::encodePng(rgba, width, height, png)) {
    setError("could not encode a " + std::to_string(width) + "x" +
             std::to_string(height) + " image");
    return;
  }
  addPng(png);
}

void OkMcpResult::setError(const std::string &message) {
  error = true;
  addText(message);
}

std::string OkMcpResult::toJsonText() const {
  json content = json::array();
  for (size_t i = 0; i < parts.size(); i++) {
    json one;
    if (parts[i].image) {
      one["type"]     = "image";
      one["data"]     = parts[i].data;
      one["mimeType"] = "image/png";
    } else {
      one["type"] = "text";
      one["text"] = parts[i].data;
    }
    content.push_back(one);
  }
  json out;
  out["content"] = content;
  out["isError"] = error;
  return out.dump();
}

const double OkMcp::LOOP_WAIT_SECONDS = 5.0;
