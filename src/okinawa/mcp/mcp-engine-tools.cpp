// src/okinawa/mcp/mcp-engine-tools.cpp
//
// MCP tools that need no HTTP: compiled in every build so tests and
// applications can call them through OkMcp::call.

#include "../render/render_target.hpp"
#include "../utils/jobs.hpp"
#include "../utils/logger.hpp"
#include "mcp-image.hpp"
#include "mcp-internal.hpp"
#include "mcp-tools.hpp"

#include <cmath>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using nlohmann::json;

namespace {

  const int    MAX_SCALE            = 16;
  const int    DEFAULT_LOG_LINES    = 50;
  const double DEFAULT_WAIT_SECONDS = 30.0;
  const double MAX_WAIT_SECONDS     = 300.0;
  const int    MAX_WAIT_FRAMES      = 600;

  const char *const VIEW_TARGET_SCHEMA = R"({
    "type": "object",
    "properties": {
      "name": {"type": "string", "description": "Registered render target. Omit to list them."},
      "region": {"type": "object", "description": "x, y, width, height in the target's pixels, origin top left.",
        "properties": {"x": {"type": "integer"}, "y": {"type": "integer"},
                       "width": {"type": "integer"}, "height": {"type": "integer"}}},
      "scale": {"type": "integer", "description": "Enlarge every pixel this many times (nearest), 1 to 16."},
      "max_size": {"type": "integer", "description": "Longest side of the returned image; shrunk with a box filter."}
    },
    "additionalProperties": false
  })";

  const char *const GET_LOG_SCHEMA = R"({
    "type": "object",
    "properties": {
      "count": {"type": "integer", "description": "Lines to return, newest last (default 50, max 1000)."},
      "min_level": {"type": "string", "enum": ["info", "warning", "error"]},
      "type": {"type": "string", "description": "Only lines of this log type (e.g. MCP, Core)."}
    },
    "additionalProperties": false
  })";

  const char *const JOBS_SCHEMA = R"({
    "type": "object",
    "properties": {
      "action": {"type": "string", "enum": ["list", "get", "cancel", "wait"]},
      "id": {"type": "integer"},
      "timeout_seconds": {"type": "number", "description": "For wait: default 30, max 300."}
    },
    "required": ["action"],
    "additionalProperties": false
  })";

  const char *const WAIT_FRAMES_SCHEMA = R"({
    "type": "object",
    "properties": {
      "frames": {"type": "integer", "description": "Frames to wait for (default 1, max 600)."}
    },
    "additionalProperties": false
  })";

  OkMcpResult viewTarget(const OkMcpArgs &args) {
    OkMcpResult r;
    if (!args.has("name")) {
      json                     list  = json::array();
      std::vector<std::string> names = OkRenderTarget::names();
      for (size_t i = 0; i < names.size(); i++) {
        OkRenderTarget *t = OkRenderTarget::findByName(names[i]);
        json            one;
        one["name"]   = names[i];
        one["width"]  = t->getWidth();
        one["height"] = t->getHeight();
        list.push_back(one);
      }
      r.addJson(list.dump());
      return r;
    }
    std::string     name   = args.getString("name", "");
    OkRenderTarget *target = OkRenderTarget::findByName(name);
    if (target == nullptr) {
      r.setError("view_target: no render target named " + name);
      return r;
    }
    std::vector<unsigned char> px;
    if (!target->readPixels(px)) {
      r.setError("view_target: " + name + " has no pixels yet");
      return r;
    }
    int width  = target->getWidth();
    int height = target->getHeight();
    if (args.has("region")) {
      OkMcpArgs   region(args.getJson("region"));
      const char *fields[4] = {"x", "y", "width", "height"};
      for (int i = 0; i < 4; i++) {
        if (!region.has(fields[i]) || region.getInt(fields[i], -1) < 0) {
          r.setError(std::string("view_target: region needs a non-negative ") +
                     fields[i]);
          return r;
        }
      }
      int                        cw = region.getInt("width", 0);
      int                        ch = region.getInt("height", 0);
      std::vector<unsigned char> cut;
      if (!OkMcpImage::crop(px, width, height, region.getInt("x", 0),
                            region.getInt("y", 0), cw, ch, cut)) {
        r.setError("view_target: region is outside the " +
                   std::to_string(width) + "x" + std::to_string(height) +
                   " target");
        return r;
      }
      px.swap(cut);
      width  = cw;
      height = ch;
    }
    int scale = args.getInt("scale", 1);
    if (scale < 1 || scale > MAX_SCALE) {
      r.setError("view_target: scale must be 1 to 16");
      return r;
    }
    if (scale > 1) {
      std::vector<unsigned char> big;
      OkMcpImage::enlarge(px, width, height, scale, big);
      px.swap(big);
      width *= scale;
      height *= scale;
    }
    std::vector<unsigned char> shown;
    int                        shownW  = 0;
    int                        shownH  = 0;
    int                        maxSize = args.getInt("max_size", 0);
    if (maxSize < 0) {
      r.setError("view_target: max_size must be 0 or more");
      return r;
    }
    OkMcpImage::fitInside(px, width, height, maxSize, shown, shownW, shownH);
    if (shownW < 1 || shownH < 1) {
      r.setError("view_target: could not resize the capture");
      return r;
    }
    r.addText(name + " " + std::to_string(target->getWidth()) + "x" +
              std::to_string(target->getHeight()) + ", shown at " +
              std::to_string(shownW) + "x" + std::to_string(shownH));
    r.addImageRgba(shown, shownW, shownH);
    return r;
  }

  const char *levelName(LogLevel level) {
    if (level == LogLevel::Error) {
      return "error";
    }
    if (level == LogLevel::Warning) {
      return "warning";
    }
    return "info";
  }

  OkMcpResult getLog(const OkMcpArgs &args) {
    std::string wanted = args.getString("min_level", "info");
    LogLevel    min    = wanted == "error"     ? LogLevel::Error
                         : wanted == "warning" ? LogLevel::Warning
                                               : LogLevel::Info;
    int         count  = args.getInt("count", DEFAULT_LOG_LINES);
    if (count < 1) {
      count = 1;
    }
    if (count > OkLogger::RECENT_LINES) {
      count = OkLogger::RECENT_LINES;
    }
    std::vector<OkLogEntry> lines =
        OkLogger::recent(count, min, args.getString("type", ""));
    json out = json::array();
    for (size_t i = 0; i < lines.size(); i++) {
      json one;
      one["time"]    = lines[i].unixSeconds;
      one["level"]   = levelName(lines[i].level);
      one["type"]    = lines[i].type;
      one["message"] = lines[i].message;
      out.push_back(one);
    }
    OkMcpResult r;
    r.addJson(out.dump());
    return r;
  }

  json jobJson(const OkJobInfo &info) {
    json one;
    one["id"]       = info.id;
    one["name"]     = info.name;
    one["status"]   = info.status;
    one["progress"] = info.progress;
    one["text"]     = info.text;
    one["seconds"]  = info.seconds;
    if (!info.error.empty()) {
      one["error"] = info.error;
    }
    if (!info.summaryJson.empty()) {
      json summary = json::parse(info.summaryJson, nullptr, false);
      one["summary"] =
          summary.is_discarded() ? json(info.summaryJson) : summary;
    }
    return one;
  }

  OkMcpResult jobsTool(const OkMcpArgs &args) {
    OkMcpResult r;
    std::string action = args.getString("action", "");
    if (action == "list") {
      std::vector<OkJobInfo> all = OkJobs::list();
      json                   out = json::array();
      for (size_t i = 0; i < all.size(); i++) {
        out.push_back(jobJson(all[i]));
      }
      r.addJson(out.dump());
      return r;
    }
    if (!args.has("id")) {
      r.setError("jobs: " + action + " needs an id");
      return r;
    }
    int id = args.getInt("id", 0);
    if (action == "cancel" && !OkJobs::cancel(id)) {
      r.setError("jobs: no job " + std::to_string(id));
      return r;
    }
    if (action == "wait") {
      double timeout = args.getNumber("timeout_seconds", DEFAULT_WAIT_SECONDS);
      if (std::isnan(timeout) || timeout < 0.0) {
        timeout = 0.0;
      }
      if (timeout > MAX_WAIT_SECONDS) {
        timeout = MAX_WAIT_SECONDS;
      }
      OkJobs::wait(id, timeout);
    }
    OkJobInfo info;
    if (!OkJobs::get(id, info)) {
      r.setError("jobs: no job " + std::to_string(id));
      return r;
    }
    r.addJson(jobJson(info).dump());
    return r;
  }

  OkMcpResult waitFramesTool(const OkMcpArgs &args) {
    int frames = args.getInt("frames", 1);
    if (frames < 1) {
      frames = 1;
    }
    if (frames > MAX_WAIT_FRAMES) {
      frames = MAX_WAIT_FRAMES;
    }
    OkMcpResult r;
    if (!OkMcp::waitFrames(frames, DEFAULT_WAIT_SECONDS)) {
      r.setError("wait_frames: timed out, or the app stopped rendering");
      return r;
    }
    r.addText("drew " + std::to_string(frames) + " frames; frame count " +
              std::to_string(OkMcp::frameCount()));
    return r;
  }

}  // namespace

void OkMcp::registerEngineTools() {
  if (hasTool("view_target")) {
    return;
  }
  registerTool("view_target",
               "Capture a named render target (a view the application draws "
               "offscreen) as a PNG. Without name, lists the targets.",
               VIEW_TARGET_SCHEMA, viewTarget, OkMcpThread::LOOP);
  registerTool("get_log",
               "Recent log lines of the running application, oldest first.",
               GET_LOG_SCHEMA, getLog, OkMcpThread::REQUEST);
  registerTool("jobs",
               "List, read, cancel or wait for long-running jobs started by "
               "the application.",
               JOBS_SCHEMA, jobsTool, OkMcpThread::REQUEST);
  registerTool("wait_frames",
               "Wait until N frames have been drawn, so a change has reached "
               "the screen before a capture.",
               WAIT_FRAMES_SCHEMA, waitFramesTool, OkMcpThread::REQUEST);
}
