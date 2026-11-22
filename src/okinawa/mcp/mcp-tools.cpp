// src/okinawa/mcp/mcp-tools.cpp
#include "mcp-tools.hpp"

#include "mcp-image.hpp"
#include "mcp-internal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <thread>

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

namespace {
  // The member `key` of an object, or null when missing.
  const json *member(const json &object, const std::string &key) {
    json::const_iterator it = object.find(key);
    if (it == object.end()) {
      return nullptr;
    }
    return &(*it);
  }
}  // namespace

std::string OkMcpArgs::getString(const std::string &key,
                                 const std::string &fallback) const {
  const json *v = member(_impl->value, key);
  if (v == nullptr || !v->is_string()) {
    return fallback;
  }
  return v->get<std::string>();
}

double OkMcpArgs::getNumber(const std::string &key, double fallback) const {
  const json *v = member(_impl->value, key);
  if (v == nullptr || !v->is_number()) {
    return fallback;
  }
  return v->get<double>();
}

int OkMcpArgs::getInt(const std::string &key, int fallback) const {
  const json *v = member(_impl->value, key);
  if (v == nullptr || !v->is_number()) {
    return fallback;
  }
  if (v->is_number_float()) {
    double d = v->get<double>();
    if (!std::isfinite(d) || d < static_cast<double>(INT_MIN) ||
        d > static_cast<double>(INT_MAX)) {
      return fallback;
    }
    return static_cast<int>(d);
  }
  if (v->is_number_unsigned()) {
    unsigned long long u = v->get<unsigned long long>();
    if (u > static_cast<unsigned long long>(INT_MAX)) {
      return fallback;
    }
    return static_cast<int>(u);
  }
  long long n = v->get<long long>();
  if (n < INT_MIN || n > INT_MAX) {
    return fallback;
  }
  return static_cast<int>(n);
}

bool OkMcpArgs::getBool(const std::string &key, bool fallback) const {
  const json *v = member(_impl->value, key);
  if (v == nullptr || !v->is_boolean()) {
    return fallback;
  }
  return v->get<bool>();
}

std::vector<std::string>
OkMcpArgs::getStringList(const std::string &key) const {
  std::vector<std::string> out;
  const json              *list = member(_impl->value, key);
  if (list == nullptr || !list->is_array()) {
    return out;
  }
  for (size_t i = 0; i < list->size(); i++) {
    if ((*list)[i].is_string()) {
      out.push_back((*list)[i].get<std::string>());
    }
  }
  return out;
}

std::string OkMcpArgs::getJson(const std::string &key) const {
  const json *v = member(_impl->value, key);
  if (v == nullptr) {
    return "";
  }
  return v->dump();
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

// Friend of OkMcpArgs and OkMcpResult: reaches their JSON for engine code.
struct OkMcpAccess {
  static OkMcpArgs args(const json &value) {
    OkMcpArgs out("");
    out._impl->value = value;
    return out;
  }

  static json result(const OkMcpResult &r) {
    json content = json::array();
    for (size_t i = 0; i < r.parts.size(); i++) {
      json one;
      if (r.parts[i].image) {
        one["type"]     = "image";
        one["data"]     = r.parts[i].data;
        one["mimeType"] = "image/png";
      } else {
        one["type"] = "text";
        one["text"] = r.parts[i].data;
      }
      content.push_back(one);
    }
    json out;
    out["content"] = content;
    out["isError"] = r.error;
    return out;
  }
};

json okMcpResultToJson(const OkMcpResult &result) {
  return OkMcpAccess::result(result);
}

std::string OkMcpResult::toJsonText() const {
  return OkMcpAccess::result(*this).dump();
}

const double OkMcp::LOOP_WAIT_SECONDS   = 5.0;
const double OkMcp::LOOP_WAIT_UNBOUNDED = -1.0;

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
    // Set at registration, unique per registration: tells a queued call
    // whether the tool it was queued for is still the one registered.
    unsigned long generation;
  };

  // get_state's own keys: a section may not replace them. Keep in sync
  // with get_state in mcp-server.cpp.
  const std::array<const char *, 11> RESERVED_STATE = {
      "camera_index", "position",     "rotation_deg", "view",
      "window",       "camera_count", "cameras",      "fps",
      "scene",        "input",        "memory",
  };

  using SectionList = std::vector<std::pair<std::string, OkMcpStateProvider>>;

  // Function-local statics: safe if a registration runs during static
  // initialisation of another translation unit.
  std::mutex &registryMutex() {
    static std::mutex m;
    return m;
  }

  std::vector<ToolEntry> &registeredTools() {
    static std::vector<ToolEntry> list;
    return list;
  }

  SectionList &sectionList() {
    static SectionList list;
    return list;
  }

  // The next registration's generation; call under the registry lock.
  // Never reused.
  unsigned long nextGeneration() {
    static unsigned long last = 0;
    last++;
    return last;
  }

  // "" for an object with object "properties" whose values are objects,
  // and a "required" (if any) that lists only declared names; otherwise
  // what is wrong.
  std::string schemaProblem(const json &schema) {
    if (!schema.is_object()) {
      return "schema is not a JSON object";
    }
    if (!schema.contains("properties") || !schema["properties"].is_object()) {
      return "schema has no object \"properties\"";
    }
    const json &props = schema["properties"];
    for (json::const_iterator it = props.begin(); it != props.end(); ++it) {
      if (!it.value().is_object()) {
        return "schema property " + it.key() +
               " is not an object (property values must be objects)";
      }
    }
    if (schema.contains("required")) {
      const json &required = schema["required"];
      if (!required.is_array()) {
        return "schema \"required\" is not an array of strings";
      }
      std::string undeclared;
      for (size_t i = 0; i < required.size(); i++) {
        if (!required[i].is_string()) {
          return "schema \"required\" is not an array of strings";
        }
        std::string key = required[i].get<std::string>();
        if (!props.contains(key)) {
          undeclared += (undeclared.empty() ? "" : ", ") + key;
        }
      }
      if (!undeclared.empty()) {
        return "schema required names undeclared " + undeclared;
      }
    }
    return "";
  }

  int findTool(const std::string &name) {
    for (size_t i = 0; i < registeredTools().size(); i++) {
      if (registeredTools()[i].name == name) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  bool addTool(const ToolEntry &entry) {
    std::scoped_lock lock(registryMutex());
    if (entry.name.empty() || findTool(entry.name) >= 0 ||
        !schemaProblem(entry.schema).empty()) {
      return false;
    }
    registeredTools().push_back(entry);
    registeredTools().back().generation = nextGeneration();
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
        std::string inner = checkValue(label + "[" + std::to_string(i) + "]",
                                       value[i], property["items"]);
        if (!inner.empty()) {
          return inner;
        }
      }
    }
    return "";
  }

  std::string validateParsed(const json &schema, const json &args) {
    const json &props = schema["properties"];
    // Open only when additionalProperties is exactly true.
    bool open = schema.contains("additionalProperties") &&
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
        for (json::const_iterator it = props.begin(); it != props.end(); ++it) {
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
    return okMcpResultToJson(r);
  }

  // "" and "null" mean no arguments. Otherwise the text must be a JSON
  // object. Returns "" and fills args, or the reason.
  const char *parseArguments(const std::string &text, json &args) {
    if (text.empty()) {
      args = json::object();
      return "";
    }
    args = json::parse(text, nullptr, false);
    if (args.is_discarded()) {
      return "arguments are not JSON";
    }
    if (args.is_null()) {
      args = json::object();
    }
    if (!args.is_object()) {
      return "arguments must be a JSON object";
    }
    return "";
  }

  // Validates and runs an entry on the calling thread.
  json runEntry(const ToolEntry &entry, const std::string &argumentsJson) {
    try {
      json        args;
      std::string why = parseArguments(argumentsJson, args);
      if (why.empty()) {
        why = validateParsed(entry.schema, args);
      }
      if (!why.empty()) {
        return errorJson(entry.name + ": " + why);
      }
      if (entry.rawHandler) {
        return entry.rawHandler(args);
      }
      OkMcpArgs typed = OkMcpAccess::args(args);
      return okMcpResultToJson(entry.handler(typed));
    } catch (const std::exception &e) {
      return errorJson(entry.name + ": " + e.what());
    } catch (...) {
      return errorJson(entry.name + ": unknown exception");
    }
  }

  bool copyEntry(const std::string &name, ToolEntry &out) {
    std::scoped_lock lock(registryMutex());
    int              i = findTool(name);
    if (i < 0) {
      return false;
    }
    out = registeredTools()[static_cast<size_t>(i)];
    return true;
  }

  // True while the tool `name` is still the registration `generation`.
  bool stillRegistered(const std::string &name, unsigned long generation) {
    std::scoped_lock lock(registryMutex());
    int              i = findTool(name);
    return i >= 0 &&
           registeredTools()[static_cast<size_t>(i)].generation == generation;
  }

}  // namespace

bool OkMcp::registerTool(const std::string  &name,
                         const std::string  &description,
                         const std::string  &inputSchemaJson,
                         const OkMcpHandler &handler, OkMcpThread thread) {
  ToolEntry entry;
  entry.name        = name;
  entry.description = description;
  entry.schema      = json::parse(inputSchemaJson, nullptr, false);
  entry.handler     = handler;
  entry.thread      = thread;
  entry.generation  = 0;
  if (entry.schema.is_discarded() || !handler) {
    return false;
  }
  return addTool(entry);
}

bool okMcpRegisterRawTool(const std::string     &name,
                          const std::string     &description,
                          const json            &inputSchema,
                          const OkMcpRawHandler &handler, OkMcpThread thread) {
  ToolEntry entry;
  entry.name        = name;
  entry.description = description;
  entry.schema      = inputSchema;
  entry.rawHandler  = handler;
  entry.thread      = thread;
  entry.generation  = 0;
  if (!handler) {
    return false;
  }
  return addTool(entry);
}

bool OkMcp::unregisterTool(const std::string &name) {
  std::scoped_lock lock(registryMutex());
  int              i = findTool(name);
  if (i < 0) {
    return false;
  }
  registeredTools().erase(registeredTools().begin() + i);
  return true;
}

bool OkMcp::hasTool(const std::string &name) {
  std::scoped_lock lock(registryMutex());
  return findTool(name) >= 0;
}

std::vector<std::string> OkMcp::toolNames() {
  std::scoped_lock         lock(registryMutex());
  std::vector<std::string> names;
  names.reserve(registeredTools().size());
  for (size_t i = 0; i < registeredTools().size(); i++) {
    names.push_back(registeredTools()[i].name);
  }
  return names;
}

std::string OkMcp::toolsListJson() {
  std::scoped_lock lock(registryMutex());
  json             list = json::array();
  for (size_t i = 0; i < registeredTools().size(); i++) {
    json one;
    one["name"]        = registeredTools()[i].name;
    one["description"] = registeredTools()[i].description;
    one["inputSchema"] = registeredTools()[i].schema;
    list.push_back(one);
  }
  return list.dump();
}

bool OkMcp::registerState(const std::string        &name,
                          const OkMcpStateProvider &provider) {
  if (name.empty() || !provider) {
    return false;
  }
  for (size_t i = 0; i < RESERVED_STATE.size(); i++) {
    if (name == RESERVED_STATE[i]) {
      return false;
    }
  }
  std::scoped_lock lock(registryMutex());
  for (size_t i = 0; i < sectionList().size(); i++) {
    if (sectionList()[i].first == name) {
      return false;
    }
  }
  std::pair<std::string, OkMcpStateProvider> section(name, provider);
  sectionList().push_back(section);
  return true;
}

bool OkMcp::unregisterState(const std::string &name) {
  std::scoped_lock lock(registryMutex());
  SectionList     &list = sectionList();
  for (size_t i = 0; i < list.size(); i++) {
    if (list[i].first == name) {
      list.erase(list.begin() + static_cast<SectionList::difference_type>(i));
      return true;
    }
  }
  return false;
}

std::string OkMcp::stateJson() {
  SectionList copy;
  {
    std::scoped_lock lock(registryMutex());
    copy = sectionList();
  }
  json out = json::object();
  for (size_t i = 0; i < copy.size(); i++) {
    json one;
    try {
      one = json::parse(copy[i].second(), nullptr, false);
      if (one.is_discarded()) {
        one          = json::object();
        one["error"] = "state provider returned invalid JSON";
      }
    } catch (const std::exception &e) {
      one          = json::object();
      one["error"] = e.what();
    } catch (...) {
      one          = json::object();
      one["error"] = "state provider threw an unknown exception";
    }
    out[copy[i].first] = one;
  }
  return out.dump();
}

std::string OkMcp::validate(const std::string &inputSchemaJson,
                            const std::string &argumentsJson) {
  json schema = json::parse(inputSchemaJson, nullptr, false);
  if (schema.is_discarded()) {
    return "schema is not JSON";
  }
  std::string problem = schemaProblem(schema);
  if (!problem.empty()) {
    return problem;
  }
  json        args;
  std::string why = parseArguments(argumentsJson, args);
  if (!why.empty()) {
    return why;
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
  std::scoped_lock lock(registryMutex());
  registeredTools().clear();
  sectionList().clear();
}

// ---------------------------------------------------------------------------
// Loop queue
// ---------------------------------------------------------------------------

namespace {

  // QUEUED -> RUNNING -> DONE, or QUEUED -> CANCELLED. The waiter, the
  // drainer and setLoopActive(false) move it under the item's mutex, so a
  // call is either cancelled before it starts or run to the end -- never
  // answered as a timeout and then run anyway, which is what the old queue
  // did.
  enum LoopState : std::uint8_t {
    LOOP_QUEUED,
    LOOP_RUNNING,
    LOOP_DONE,
    LOOP_CANCELLED,
  };

  struct LoopItem {
    std::function<void()>   work;
    std::mutex              mutex;
    std::condition_variable changed;
    LoopState               state;
    std::exception_ptr      failure;  // what the work threw, if anything
  };

  using LoopQueue = std::deque<std::shared_ptr<LoopItem>>;

  // NEVER: no loop was ever turned on, so work runs inline wherever it is
  // asked for. ACTIVE: work from other threads is queued for the loop.
  // STOPPED: the loop was on and is not any more; only its own thread may
  // still run work. Zero is NEVER, so a zero-initialised LoopShared starts
  // there.
  enum LoopMode : std::uint8_t {
    LOOP_NEVER = 0,
    LOOP_ACTIVE,
    LOOP_STOPPED,
  };

  // The queue and who drains it. Lock order: mutex, then an item's mutex.
  struct LoopShared {
    std::mutex      mutex;
    LoopQueue       queue;
    std::thread::id thread;  // set by setLoopThread or the last drain
    LoopMode        mode;
  };

  struct FrameClock {
    std::mutex              mutex;
    std::condition_variable drawn;
    unsigned long           count;
    int                     waiters;  // threads inside waitFrames
  };

  // Function-local statics, like the registry's.
  LoopShared &loopShared() {
    static LoopShared shared = {};
    return shared;
  }

  FrameClock &frameClock() {
    static FrameClock clock = {};
    return clock;
  }

  const double MAX_WAIT_SECONDS = 3600.0;

  // A negative wait has no limit.
  bool unbounded(double seconds) {
    return seconds < 0.0;
  }

  // NaN is no wait; long waits stop at an hour. Negative ones are
  // unbounded and never reach here.
  std::chrono::milliseconds toMs(double seconds) {
    if (!(seconds > 0.0)) {
      return std::chrono::milliseconds(0);
    }
    seconds = std::min(seconds, MAX_WAIT_SECONDS);
    return std::chrono::milliseconds(static_cast<long>(seconds * 1000.0));
  }

  // Waits on `cv` until `done` holds, at most `seconds` (negative: with
  // no limit). Whoever ends the wait early (setLoopActive(false), a drain)
  // must make `done` true, so an unbounded wait cannot be left hanging.
  template <typename Predicate>
  void waitFor(std::condition_variable &cv, std::unique_lock<std::mutex> &lock,
               double seconds, Predicate done) {
    if (unbounded(seconds)) {
      cv.wait(lock, done);
    } else {
      cv.wait_for(lock, toMs(seconds), done);
    }
  }

  LoopMode loopMode() {
    LoopShared      &shared = loopShared();
    std::scoped_lock lock(shared.mutex);
    return shared.mode;
  }

  bool loopIsActive() {
    return loopMode() == LOOP_ACTIVE;
  }

  // Cancels every call in `dropped` still waiting to start, and wakes
  // every wait for frames so it sees the loop's new state.
  void releaseWaiters(LoopQueue &dropped) {
    for (size_t i = 0; i < dropped.size(); i++) {
      const std::shared_ptr<LoopItem> &item = dropped[i];
      {
        std::scoped_lock lock(item->mutex);
        if (item->state != LOOP_QUEUED) {
          continue;
        }
        item->state = LOOP_CANCELLED;
      }
      item->changed.notify_all();
    }
    // Taking the clock's mutex orders this after a waiter's check, so no
    // wake-up is lost.
    FrameClock &clock = frameClock();
    {
      std::scoped_lock lock(clock.mutex);
    }
    clock.drawn.notify_all();
  }

  bool onLoopThread() {
    LoopShared      &shared = loopShared();
    std::scoped_lock lock(shared.mutex);
    return std::this_thread::get_id() == shared.thread;
  }

  // Calls still waiting to start in `queue`.
  size_t countQueued(const LoopQueue &queue) {
    size_t queued = 0;
    for (size_t i = 0; i < queue.size(); i++) {
      std::scoped_lock lock(queue[i]->mutex);
      if (queue[i]->state == LOOP_QUEUED) {
        queued++;
      }
    }
    return queued;
  }

}  // namespace

size_t okMcpLoopPending() {
  LoopShared      &shared = loopShared();
  std::scoped_lock lock(shared.mutex);
  return countQueued(shared.queue);
}

void OkMcp::setLoopActive(bool active) {
  LoopShared &shared = loopShared();
  LoopQueue   dropped;
  {
    std::scoped_lock lock(shared.mutex);
    if (active) {
      // A loop that stopped is a new loop when it comes back: the thread
      // that drained it before is not known to drain this one.
      if (shared.mode == LOOP_STOPPED) {
        shared.thread = std::thread::id();
      }
      shared.mode = LOOP_ACTIVE;
      return;
    }
    // The thread is kept: work asked for on it still runs, inline.
    shared.mode = LOOP_STOPPED;
    dropped.swap(shared.queue);
  }
  // Nothing drains any more: release every call still waiting to start,
  // and every wait for frames that will not come.
  releaseWaiters(dropped);
}

void OkMcp::resetLoop() {
  LoopShared &shared = loopShared();
  LoopQueue   dropped;
  {
    std::scoped_lock lock(shared.mutex);
    shared.mode   = LOOP_NEVER;
    shared.thread = std::thread::id();
    dropped.swap(shared.queue);
  }
  releaseWaiters(dropped);
}

void OkMcp::setLoopThread() {
  LoopShared      &shared = loopShared();
  std::scoped_lock lock(shared.mutex);
  shared.thread = std::this_thread::get_id();
}

bool OkMcp::runOnLoop(const std::function<void()> &work,
                      double                       timeoutSeconds) {
  std::shared_ptr<LoopItem> item = std::make_shared<LoopItem>();
  item->work                     = work;
  item->state                    = LOOP_QUEUED;
  bool inlineRun;
  {
    // Decided and queued under one lock, so setLoopActive(false) cannot
    // slip in between and leave this call queued with nobody to drain it.
    LoopShared      &shared = loopShared();
    std::scoped_lock lock(shared.mutex);
    bool             onThread = std::this_thread::get_id() == shared.thread;
    if (shared.mode == LOOP_STOPPED && !onThread) {
      return false;  // nobody drains, and this is not the thread to run it
    }
    inlineRun = shared.mode == LOOP_NEVER || onThread;
    if (!inlineRun) {
      shared.queue.push_back(item);
    }
  }
  if (inlineRun) {
    work();
    return true;
  }
  std::unique_lock<std::mutex> lock(item->mutex);
  waitFor(item->changed, lock, timeoutSeconds, [item] {
    return item->state == LOOP_DONE || item->state == LOOP_CANCELLED;
  });
  if (item->state == LOOP_QUEUED) {
    item->state = LOOP_CANCELLED;
  }
  if (item->state == LOOP_CANCELLED) {
    return false;
  }
  // Started: a frame cannot be stopped halfway, so wait for its end.
  item->changed.wait(lock, [item] { return item->state == LOOP_DONE; });
  if (item->failure) {
    std::rethrow_exception(item->failure);
  }
  return true;
}

void OkMcp::drainLoop() {
  LoopShared &shared = loopShared();
  LoopQueue   local;
  {
    std::scoped_lock lock(shared.mutex);
    if (shared.mode == LOOP_ACTIVE) {
      shared.thread = std::this_thread::get_id();
    }
    local.swap(shared.queue);
  }
  for (size_t i = 0; i < local.size(); i++) {
    const std::shared_ptr<LoopItem> &item = local[i];
    {
      std::scoped_lock lock(item->mutex);
      if (item->state != LOOP_QUEUED) {
        continue;
      }
      item->state = LOOP_RUNNING;
    }
    std::exception_ptr failure;
    try {
      item->work();
    } catch (...) {
      // Handed to the caller, as if the work had run inline.
      failure = std::current_exception();
    }
    {
      std::scoped_lock lock(item->mutex);
      item->failure = failure;
      item->state   = LOOP_DONE;
    }
    item->changed.notify_all();
  }
  FrameClock &clock = frameClock();
  {
    std::scoped_lock lock(clock.mutex);
    clock.count++;
  }
  clock.drawn.notify_all();
}

unsigned long OkMcp::frameCount() {
  FrameClock      &clock = frameClock();
  std::scoped_lock lock(clock.mutex);
  return clock.count;
}

bool OkMcp::waitFrames(int frames, double timeoutSeconds) {
  if (frames <= 0) {
    return true;
  }
  LoopMode mode = loopMode();
  if (mode == LOOP_NEVER) {
    return true;  // no loop: there is nothing to wait for
  }
  if (mode == LOOP_STOPPED || onLoopThread()) {
    // Stopped, no frame will come; on the loop thread, frames are drawn by
    // this thread, so they never come either.
    return false;
  }
  FrameClock                  &clock = frameClock();
  std::unique_lock<std::mutex> lock(clock.mutex);
  unsigned long target = clock.count + static_cast<unsigned long>(frames);
  clock.waiters++;
  // Lock order here: the clock's mutex, then the loop's (loopIsActive).
  // Nothing takes them the other way round.
  waitFor(clock.drawn, lock, timeoutSeconds, [&clock, target] {
    return clock.count >= target || !loopIsActive();
  });
  clock.waiters--;
  return clock.count >= target;
}

int okMcpFrameWaiters() {
  FrameClock      &clock = frameClock();
  std::scoped_lock lock(clock.mutex);
  return clock.waiters;
}

std::string OkMcp::dispatch(const std::string &name,
                            const std::string &argumentsJson) {
  ToolEntry entry;
  if (!copyEntry(name, entry)) {
    return errorJson("unknown tool: " + name).dump();
  }
  if (entry.thread == OkMcpThread::REQUEST) {
    return runEntry(entry, argumentsJson).dump();
  }
  // Shared rather than captured from the reference: that would make the
  // closure hold a const string, copied (and able to throw) on every move.
  std::shared_ptr<std::string> arguments =
      std::make_shared<std::string>(argumentsJson);
  std::shared_ptr<json> result = std::make_shared<json>();
  bool                  ran    = runOnLoop([entry, arguments, result] {
    // The tool may have gone, or been replaced, while the call waited.
    if (!stillRegistered(entry.name, entry.generation)) {
      *result =
          errorJson(entry.name + ": the tool was unregistered before it ran");
      return;
    }
    *result = runEntry(entry, *arguments);
  });
  if (!ran) {
    // Two reasons, and an agent acts differently on each: a loop that has
    // stopped refused the call at once (the app is shutting down; retrying
    // is pointless), while one that is merely late may answer a retry.
    if (loopMode() == LOOP_STOPPED) {
      return errorJson(name + ": the loop has stopped (the app is shutting "
                              "down); it did not run")
          .dump();
    }
    return errorJson(name + ": timed out before it started (is the app "
                            "rendering?); it did not run")
        .dump();
  }
  return result->dump();
}
