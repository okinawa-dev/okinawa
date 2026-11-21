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

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using nlohmann::json;

namespace {

  const int    MAX_SCALE                = 16;
  const int    DEFAULT_LOG_LINES        = 50;
  const double DEFAULT_WAIT_SECONDS     = 30.0;
  const double MAX_WAIT_SECONDS         = 300.0;
  const int    MAX_WAIT_FRAMES          = 600;
  const double MIN_FRAME_WAIT_SECONDS   = 10.0;
  const double FRAMES_PER_SECOND_BUDGET = 10.0;
  const size_t MAX_OUTPUT_PIXELS        = static_cast<size_t>(16) * 1024 * 1024;

  const char *const VIEW_TARGET_SCHEMA = R"({
    "type": "object",
    "properties": {
      "name": {"type": "string", "description": "Registered render target. Omit to list them."},
      "region": {"type": "object", "description": "x, y, width, height in the target's pixels, origin top left.",
        "properties": {"x": {"type": "integer"}, "y": {"type": "integer"},
                       "width": {"type": "integer"}, "height": {"type": "integer"}}},
      "scale": {"type": "integer", "description": "Enlarge every pixel this many times (nearest), 1 to 16. Images above 16 Mpx are refused; with max_size the enlarge stops once it can shrink to that size."},
      "max_size": {"type": "integer", "description": "Longest side of the returned image; shrunk with a box filter."}
    },
    "additionalProperties": false
  })";

  const char *const GET_LOG_SCHEMA = R"({
    "type": "object",
    "properties": {
      "count": {"type": "integer", "description": "Lines to return (default 50, clamped to 1..1000), oldest first."},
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
      "frames": {"type": "integer", "description": "Frames to wait for (default 1, clamped to 1..600). Times out after max(10 s, frames/10 s)."}
    },
    "additionalProperties": false
  })";

  // What view_target reads on the loop thread: the list of targets, or
  // one target's pixels. Everything else happens on the request thread.
  struct TargetRead {
    json                       list;  // the listing, when no name was given
    bool                       found;
    bool                       hasPixels;
    std::vector<unsigned char> px;
    int                        width;
    int                        height;
  };

  // Lists the targets, or reads one: the only part of view_target that
  // touches the targets and OpenGL. Runs on the loop thread.
  void readTarget(bool listing, const std::string &name, TargetRead &out) {
    if (listing) {
      out.list                       = json::array();
      std::vector<std::string> names = OkRenderTarget::names();
      for (size_t i = 0; i < names.size(); i++) {
        OkRenderTarget *t = OkRenderTarget::findByName(names[i]);
        if (t == nullptr) {
          continue;
        }
        json one;
        one["name"]   = names[i];
        one["width"]  = t->getWidth();
        one["height"] = t->getHeight();
        out.list.push_back(one);
      }
      return;
    }
    OkRenderTarget *target = OkRenderTarget::findByName(name);
    if (target == nullptr) {
      return;
    }
    out.found     = true;
    out.width     = target->getWidth();
    out.height    = target->getHeight();
    out.hasPixels = target->readPixels(out.px);
  }

  /**
   * @brief Captures a named render target, or lists them.
   *
   * A REQUEST tool: only the lookup and the read-back run on the loop
   * thread, through OkMcp::runOnLoop; the crop, the enlarge, the shrink and
   * the PNG encoding run here, on the request thread, so a capture costs
   * the frame no more than the copy (as view_frame's does). The arguments
   * are checked before the loop is asked for anything.
   */
  OkMcpResult viewTarget(const OkMcpArgs &args) {
    OkMcpResult r;
    bool        listing = !args.has("name");
    std::string name    = args.getString("name", "");
    bool        cutOut  = args.has("region");
    int         rx      = 0;
    int         ry      = 0;
    int         cw      = 0;
    int         ch      = 0;
    if (cutOut) {
      json        region = json::parse(args.getJson("region"), nullptr, false);
      std::string why = okMcpReadRegion("view_target", region, rx, ry, cw, ch);
      if (!why.empty()) {
        r.setError(why);
        return r;
      }
    }
    int scale = args.getInt("scale", 1);
    if (scale < 1 || scale > MAX_SCALE) {
      r.setError("view_target: scale must be 1 to 16");
      return r;
    }
    int maxSize = args.getInt("max_size", 0);
    if (maxSize < 0) {
      r.setError("view_target: max_size must be 0 or more");
      return r;
    }

    std::shared_ptr<TargetRead> read = std::make_shared<TargetRead>();
    read->found                      = false;
    read->hasPixels                  = false;
    read->width                      = 0;
    read->height                     = 0;
    bool ran                         = OkMcp::runOnLoop(
        [listing, name, read] { readTarget(listing, name, *read); });
    if (!ran) {
      r.setError("view_target: did not run: the loop did not start it in "
                 "time (is the app rendering?), or it has stopped");
      return r;
    }
    if (listing) {
      r.addJson(read->list.dump());
      return r;
    }
    if (!read->found) {
      r.setError("view_target: no render target named " + name);
      return r;
    }
    if (!read->hasPixels) {
      r.setError("view_target: " + name + " has no pixels yet");
      return r;
    }
    std::vector<unsigned char> &px      = read->px;
    int                         width   = read->width;
    int                         height  = read->height;
    int                         targetW = width;
    int                         targetH = height;
    if (cutOut) {
      std::vector<unsigned char> cut;
      if (!OkMcpImage::crop(px, width, height, rx, ry, cw, ch, cut)) {
        r.setError("view_target: region is outside the " +
                   std::to_string(width) + "x" + std::to_string(height) +
                   " target");
        return r;
      }
      px.swap(cut);
      width  = cw;
      height = ch;
    }
    // The result is crop, enlarge, shrink. When the shrink would undo most of
    // the enlarge, enlarge only as far as needed to still shrink to the same
    // size, so the intermediate image stays small.
    int longest = width > height ? width : height;
    if (maxSize > 0 && scale > 1 && longest * scale > maxSize) {
      scale = (maxSize + longest - 1) / longest;
    }
    size_t pixels = static_cast<size_t>(width) * scale *
                    static_cast<size_t>(height) * scale;
    if (pixels > MAX_OUTPUT_PIXELS) {
      r.setError("view_target: a " + std::to_string(width * scale) + "x" +
                 std::to_string(height * scale) +
                 " image is too large (limit 16 Mpx); use a smaller region "
                 "or scale");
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
    int                        shownW = 0;
    int                        shownH = 0;
    OkMcpImage::fitInside(px, width, height, maxSize, shown, shownW, shownH);
    if (shownW < 1 || shownH < 1) {
      r.setError("view_target: could not resize the capture");
      return r;
    }
    r.addText(name + " " + std::to_string(targetW) + "x" +
              std::to_string(targetH) + ", shown at " + std::to_string(shownW) +
              "x" + std::to_string(shownH));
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
    LogLevel    min    = LogLevel::Info;
    if (wanted == "error") {
      min = LogLevel::Error;
    } else if (wanted == "warning") {
      min = LogLevel::Warning;
    }
    // A copy, so std::min does not take the address of a constant that
    // has no definition outside its class.
    const int most  = OkLogger::RECENT_LINES;
    int       count = args.getInt("count", DEFAULT_LOG_LINES);
    count           = std::min(std::max(count, 1), most);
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
      timeout = std::min(timeout, MAX_WAIT_SECONDS);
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
    int frames =
        std::min(std::max(args.getInt("frames", 1), 1), MAX_WAIT_FRAMES);
    OkMcpResult r;
    double      budget = frames / FRAMES_PER_SECOND_BUDGET;
    double      timeout =
        budget > MIN_FRAME_WAIT_SECONDS ? budget : MIN_FRAME_WAIT_SECONDS;
    unsigned long before = OkMcp::frameCount();
    bool          ok     = OkMcp::waitFrames(frames, timeout);
    bool          drew =
        OkMcp::frameCount() - before >= static_cast<unsigned long>(frames);
    if (!ok) {
      r.setError("wait_frames: timed out, or the app stopped rendering");
      return r;
    }
    if (!drew) {
      // waitFrames answers true at once when no loop was ever activated.
      r.addText(
          "wait_frames: no render loop is running; nothing was waited for");
      return r;
    }
    r.addText("drew " + std::to_string(frames) + " frames; frame count " +
              std::to_string(OkMcp::frameCount()));
    return r;
  }

}  // namespace

bool okMcpReadIntAtLeast(const json &value, int least, int &out) {
  if (!value.is_number()) {
    return false;
  }
  double d = value.get<double>();
  if (!std::isfinite(d) || d < least || std::floor(d) != d) {
    return false;
  }
  out = d > static_cast<double>(INT_MAX) ? INT_MAX : static_cast<int>(d);
  return true;
}

std::string okMcpReadRegion(const std::string &tool, const json &region, int &x,
                            int &y, int &width, int &height) {
  const std::array<const char *, 4> fields = {"x", "y", "width", "height"};
  const std::array<int *, 4>        slots  = {&x, &y, &width, &height};
  // A corner may sit on the edge; a side must be at least a pixel.
  const std::array<int, 4>          least  = {0, 0, 1, 1};
  const std::array<const char *, 4> wanted = {
      "a non-negative integer",
      "a non-negative integer",
      "a positive integer",
      "a positive integer",
  };
  for (size_t i = 0; i < fields.size(); i++) {
    if (!region.is_object() || !region.contains(fields[i]) ||
        !okMcpReadIntAtLeast(region[fields[i]], least[i], *slots[i])) {
      return tool + ": region needs " + wanted[i] + " " + fields[i];
    }
  }
  return "";
}

void OkMcp::registerEngineTools() {
  if (hasTool("view_target")) {
    return;
  }
  registerTool("view_target",
               "Capture a named render target (a view the application draws "
               "offscreen) as a PNG. Without name, lists the targets.",
               VIEW_TARGET_SCHEMA, viewTarget, OkMcpThread::REQUEST);
  registerTool("get_log",
               "Recent log lines of the running application, oldest first.",
               GET_LOG_SCHEMA, getLog, OkMcpThread::REQUEST);
  registerTool("jobs",
               "List, read, cancel or wait for long-running jobs started by "
               "the application. Cancel is cooperative: the returned status "
               "may still be running until the job notices.",
               JOBS_SCHEMA, jobsTool, OkMcpThread::REQUEST);
  registerTool("wait_frames",
               "Wait until N frames have been drawn, so a change has reached "
               "the screen before a capture.",
               WAIT_FRAMES_SCHEMA, waitFramesTool, OkMcpThread::REQUEST);
}
