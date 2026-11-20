// src/okinawa/mcp/mcp-tools.cpp
#include "mcp-tools.hpp"

#include "mcp-image.hpp"
#include "mcp-internal.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stdexcept>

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

// ---------------------------------------------------------------------------
// Registry
// ---------------------------------------------------------------------------

namespace {

  struct ToolEntry {
    std::string     name;
    std::string     description;
    json            schema;
    OkMcpHandler    handler;     // empty for raw tools
    OkMcpRawHandler rawHandler;  // empty for public tools
    OkMcpThread     thread;
  };

  // get_state's own keys: a section may not replace them.
  const char *const RESERVED_STATE[] = {
      "camera_index", "position", "rotation_deg", "view",   "window",
      "camera_count", "cameras",  "fps",          "scene",  "input",
      "memory"};

  std::mutex                                         registryMutex;
  std::vector<ToolEntry>                             tools;
  std::vector<std::pair<std::string, OkMcpStateProvider>> sections;

  bool schemaIsUsable(const json &schema) {
    return schema.is_object() && schema.contains("properties") &&
           schema["properties"].is_object();
  }

  int findTool(const std::string &name) {
    for (size_t i = 0; i < tools.size(); i++) {
      if (tools[i].name == name) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  bool addTool(const ToolEntry &entry) {
    std::scoped_lock lock(registryMutex);
    if (entry.name.empty() || findTool(entry.name) >= 0 ||
        !schemaIsUsable(entry.schema)) {
      return false;
    }
    tools.push_back(entry);
    return true;
  }

  std::string typeName(const std::string &type) {
    if (type == "integer") {
      return "an integer";
    }
    if (type == "array" || type == "object") {
      return "an " + type;
    }
    return "a " + type;
  }

  bool hasType(const json &value, const std::string &type) {
    if (type == "string") {
      return value.is_string();
    }
    if (type == "number") {
      return value.is_number();
    }
    if (type == "integer") {
      if (value.is_number_integer()) {
        return true;
      }
      if (value.is_number_float()) {
        double d = value.get<double>();
        return std::floor(d) == d;
      }
      return false;
    }
    if (type == "boolean") {
      return value.is_boolean();
    }
    if (type == "array") {
      return value.is_array();
    }
    if (type == "object") {
      return value.is_object();
    }
    return true;  // a type this checker does not know is not refused
  }

  // "" when value fits the property's type, enum and item type.
  std::string checkValue(const std::string &label, const json &value,
                         const json &property) {
    if (property.contains("type") && property["type"].is_string()) {
      std::string type = property["type"].get<std::string>();
      if (!hasType(value, type)) {
        return label + " must be " + typeName(type);
      }
    }
    if (property.contains("enum") && property["enum"].is_array()) {
      const json &options = property["enum"];
      bool        found   = false;
      std::string listed;
      for (size_t i = 0; i < options.size(); i++) {
        if (options[i] == value) {
          found = true;
        }
        if (!listed.empty()) {
          listed += ", ";
        }
        listed += options[i].is_string() ? options[i].get<std::string>()
                                         : options[i].dump();
      }
      if (!found) {
        return label + " must be one of: " + listed;
      }
    }
    if (value.is_array() && property.contains("items") &&
        property["items"].is_object()) {
      for (size_t i = 0; i < value.size(); i++) {
        std::string inner = checkValue(
            label + "[" + std::to_string(i) + "]", value[i], property["items"]);
        if (!inner.empty()) {
          return inner;
        }
      }
    }
    return "";
  }

  std::string validateParsed(const json &schema, const json &args) {
    const json &props = schema["properties"];
    bool        open  = schema.contains("additionalProperties") &&
                    schema["additionalProperties"].is_boolean() &&
                    schema["additionalProperties"].get<bool>();
    if (!open) {
      std::string unknown;
      for (json::const_iterator it = args.begin(); it != args.end(); ++it) {
        if (!props.contains(it.key())) {
          unknown += (unknown.empty() ? "" : ", ") + it.key();
        }
      }
      if (!unknown.empty()) {
        std::string taken;
        for (json::const_iterator it = props.begin(); it != props.end();
             ++it) {
          taken += (taken.empty() ? "" : ", ") + it.key();
        }
        return "no such argument: " + unknown +
               ". It takes: " + (taken.empty() ? "(none)" : taken);
      }
    }
    if (schema.contains("required") && schema["required"].is_array()) {
      const json &required = schema["required"];
      for (size_t i = 0; i < required.size(); i++) {
        std::string key = required[i].get<std::string>();
        if (!args.contains(key)) {
          return "missing argument: " + key;
        }
      }
    }
    for (json::const_iterator it = args.begin(); it != args.end(); ++it) {
      if (props.contains(it.key())) {
        std::string why = checkValue(it.key(), it.value(), props[it.key()]);
        if (!why.empty()) {
          return why;
        }
      }
    }
    return "";
  }

  json errorJson(const std::string &message) {
    OkMcpResult r;
    r.setError(message);
    return json::parse(r.toJsonText());
  }

  // Validates and runs an entry on the calling thread.
  json runEntry(const ToolEntry &entry, const std::string &argumentsJson) {
    json args = argumentsJson.empty()
                    ? json::object()
                    : json::parse(argumentsJson, nullptr, false);
    if (args.is_null()) {
      args = json::object();
    }
    if (args.is_discarded() || !args.is_object()) {
      return errorJson(entry.name + ": arguments are not JSON");
    }
    std::string why = validateParsed(entry.schema, args);
    if (!why.empty()) {
      return errorJson(entry.name + ": " + why);
    }
    try {
      if (entry.rawHandler) {
        return entry.rawHandler(args);
      }
      OkMcpArgs typed(args.dump());
      return json::parse(entry.handler(typed).toJsonText());
    } catch (const std::exception &e) {
      return errorJson(entry.name + ": " + e.what());
    } catch (...) {
      return errorJson(entry.name + ": unknown exception");
    }
  }

  bool copyEntry(const std::string &name, ToolEntry &out) {
    std::scoped_lock lock(registryMutex);
    int              i = findTool(name);
    if (i < 0) {
      return false;
    }
    out = tools[static_cast<size_t>(i)];
    return true;
  }

}  // namespace

bool OkMcp::registerTool(const std::string &name,
                         const std::string &description,
                         const std::string &inputSchemaJson,
                         const OkMcpHandler &handler, OkMcpThread thread) {
  ToolEntry entry;
  entry.name        = name;
  entry.description = description;
  entry.schema      = json::parse(inputSchemaJson, nullptr, false);
  entry.handler     = handler;
  entry.thread      = thread;
  if (entry.schema.is_discarded() || !handler) {
    return false;
  }
  return addTool(entry);
}

bool okMcpRegisterRawTool(const std::string &name,
                          const std::string &description,
                          const json &inputSchema,
                          const OkMcpRawHandler &handler, OkMcpThread thread) {
  ToolEntry entry;
  entry.name        = name;
  entry.description = description;
  entry.schema      = inputSchema;
  entry.rawHandler  = handler;
  entry.thread      = thread;
  if (!handler) {
    return false;
  }
  return addTool(entry);
}

bool OkMcp::unregisterTool(const std::string &name) {
  std::scoped_lock lock(registryMutex);
  int              i = findTool(name);
  if (i < 0) {
    return false;
  }
  tools.erase(tools.begin() + i);
  return true;
}

bool OkMcp::hasTool(const std::string &name) {
  std::scoped_lock lock(registryMutex);
  return findTool(name) >= 0;
}

std::vector<std::string> OkMcp::toolNames() {
  std::scoped_lock         lock(registryMutex);
  std::vector<std::string> names;
  for (size_t i = 0; i < tools.size(); i++) {
    names.push_back(tools[i].name);
  }
  return names;
}

std::string OkMcp::toolsListJson() {
  std::scoped_lock lock(registryMutex);
  json             list = json::array();
  for (size_t i = 0; i < tools.size(); i++) {
    json one;
    one["name"]        = tools[i].name;
    one["description"] = tools[i].description;
    one["inputSchema"] = tools[i].schema;
    list.push_back(one);
  }
  return list.dump();
}

bool OkMcp::registerState(const std::string        &name,
                          const OkMcpStateProvider &provider) {
  size_t reserved = sizeof(RESERVED_STATE) / sizeof(RESERVED_STATE[0]);
  for (size_t i = 0; i < reserved; i++) {
    if (name == RESERVED_STATE[i]) {
      return false;
    }
  }
  std::scoped_lock lock(registryMutex);
  for (size_t i = 0; i < sections.size(); i++) {
    if (sections[i].first == name) {
      return false;
    }
  }
  sections.push_back(std::make_pair(name, provider));
  return true;
}

std::string OkMcp::stateJson() {
  std::vector<std::pair<std::string, OkMcpStateProvider>> copy;
  {
    std::scoped_lock lock(registryMutex);
    copy = sections;
  }
  json out = json::object();
  for (size_t i = 0; i < copy.size(); i++) {
    json one = json::parse(copy[i].second(), nullptr, false);
    if (one.is_discarded()) {
      one          = json::object();
      one["error"] = "state provider returned invalid JSON";
    }
    out[copy[i].first] = one;
  }
  return out.dump();
}

std::string OkMcp::validate(const std::string &inputSchemaJson,
                            const std::string &argumentsJson) {
  json schema = json::parse(inputSchemaJson, nullptr, false);
  if (schema.is_discarded() || !schemaIsUsable(schema)) {
    return "schema is not an object with properties";
  }
  json args = json::parse(argumentsJson, nullptr, false);
  if (args.is_discarded() || !args.is_object()) {
    return "arguments are not JSON";
  }
  return validateParsed(schema, args);
}

std::string OkMcp::call(const std::string &name,
                        const std::string &argumentsJson) {
  ToolEntry entry;
  if (!copyEntry(name, entry)) {
    return errorJson("unknown tool: " + name).dump();
  }
  return runEntry(entry, argumentsJson).dump();
}

void OkMcp::clear() {
  std::scoped_lock lock(registryMutex);
  tools.clear();
  sections.clear();
}
