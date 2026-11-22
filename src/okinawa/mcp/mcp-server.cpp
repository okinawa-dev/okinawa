// The whole implementation is gated on OKINAWA_WITH_MCP (resolved by
// mcp-config.hpp from NDEBUG / the xmake "mcp" option). When the server is not
// compiled in, this is an empty translation unit, so no MCP/HTTP code (or its
// header-only dependencies) ends up in the binary.
#include "../math/frustum.hpp"
#include "mcp-config.hpp"
#ifdef OKINAWA_WITH_MCP

#include "mcp-server.hpp"

#include "mcp-image.hpp"
#include "mcp-internal.hpp"
#include "mcp-tools.hpp"

#include "../avatar/avatar.hpp"
#include "../config/config.hpp"
#include "../core/core.hpp"  // OkCore + OpenGL / GLFW headers
#include "../core/object.hpp"
#include "../gui/console.hpp"
#include "../gui/stats.hpp"
#include "../handlers/scenes.hpp"
#include "../input/input.hpp"
#include "../input/keys.hpp"
#include "../item/item.hpp"
#include "../math/point.hpp"
#include "../math/rotation.hpp"
#include "../scene/scene.hpp"
#include "../utils/logger.hpp"

#include <array>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef __APPLE__
#include <mach/mach.h>
#endif
#ifndef _WIN32
// The probe that tells a port in use from one that cannot be bound.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using nlohmann::json;

namespace {

  const double kPi          = 3.14159265358979323846;
  const double kHalfTurnDeg = 180.0;
  // Bytes per mebibyte, for the resident-memory report.
  const double kBytesPerMiB = 1024.0 * 1024.0;
  // Default hold for an injected key, and the milliseconds-per-second
  // divisor the durations are expressed in.
  const double kDefaultHoldMs = 120.0;
  const double kMsPerSecond   = 1000.0;
  // Slack added to the hold before the pose is read, so the loop has
  // rendered at least one frame past the release.
  const long kClickHoldMs  = 60;
  const long kDragStepMs   = 16;
  const long kPoseSettleMs = 40;
  // The longest a mouse call waits for the injected pointer to deliver
  // what it was given (a held-back press, the steps queued behind it):
  // a loop that has stopped drawing frames must not hold the call.
  const long kPointerWaitMs = 2000;
  // Mean this far above the median means long frames are dragging it:
  // that is what a hitch looks like in a summary.
  const float kHitchRatio = 1.15f;
  // The largest image view_frame hands an agent, as view_target does: an
  // image that big is no use to read and costs a frame to build.
  const double kMaxShownPixels = 16.0 * 1024.0 * 1024.0;
  // JSON-RPC 2.0 error codes and the HTTP status a notification gets.
  const int kJsonRpcParseError     = -32700;
  const int kJsonRpcMethodNotFound = -32601;
  const int kHttpAccepted          = 202;
  // Frame-rate smoothing: one part of the new reading to nine of the
  // running value, so a single slow frame does not swing the report.
  const double      kFpsSmoothing    = 0.9;
  const char *const kProtocolVersion = "2024-11-05";
  const char *const kServerName      = "okinawa";
  const char *const kServerVersion   = "0.1.0";

  // Measured frame rate, written by frameDrawn and read by get_state,
  // both on the loop thread. Here rather than in the server because the
  // tools are plain functions in the registry, not members.
  double measuredFps = 0.0;

  // How many servers are serving: started and not stopped. The built-ins
  // reach the engine only while one is, so a built-in called after its
  // server stopped (or registered by a server that went away) refuses
  // rather than running with nothing behind it. Atomic: requests read it
  // on their own threads.
  std::atomic<int> servingServers(0);

  double radToDeg(double r) {
    return r * kHalfTurnDeg / kPi;
  }

  // Resident set size in MB (macOS), or -1 if unavailable.
  double residentMb() {
#ifdef __APPLE__
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t      count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&info),
                  &count) == KERN_SUCCESS) {
      return static_cast<double>(info.resident_size) / kBytesPerMiB;
    }
#endif
    return -1.0;
  }

  // Read the active camera's pose. Must be called on the engine loop thread.
  json cameraPoseJson() {
    json      p;
    OkCamera *cam = OkCore::getCamera();
    if (cam == nullptr) {
      p["error"] = "no active camera";
      return p;
    }
    OkPoint    pos    = cam->getPosition();
    OkRotation rot    = cam->getRotation();
    p["camera_index"] = OkCore::getCurrentCameraIndex();
    p["position"]     = {{"x", pos.x()}, {"y", pos.y()}, {"z", pos.z()}};
    p["rotation_deg"] = {{"pitch", radToDeg(rot.getPitch())},
                         {"yaw", radToDeg(rot.getYaw())},
                         {"roll", radToDeg(rot.getRoll())}};
    return p;
  }

  // The modifier bits, written out: "ctrl+shift", or "" for none. A
  // report is read by a person or by an agent, and neither of them
  // should have to decode a bitmask.
  std::string modifierNames(int mods) {
    std::string out;
    if (mods & OkInput::OK_MOD_CTRL) {
      out += out.empty() ? "ctrl" : "+ctrl";
    }
    if (mods & OkInput::OK_MOD_SHIFT) {
      out += out.empty() ? "shift" : "+shift";
    }
    if (mods & OkInput::OK_MOD_ALT) {
      out += out.empty() ? "alt" : "+alt";
    }
    if (mods & OkInput::OK_MOD_SUPER) {
      out += out.empty() ? "super" : "+super";
    }
    return out;
  }

  // Whether the person at the window can drive the app, and for how much
  // longer it is being ignored. Loop thread.
  json inputStateJson() {
    double left = OkCore::userInputBlockedFor();
    json   r;
    r["user_input_enabled"] = left == 0.0;
    if (left > 0.0) {
      r["blocked_for_seconds"] = left;
    } else if (left < 0.0) {
      // No deadline: the launch flag, or a deliberate zero.
      r["blocked_for_seconds"] = nullptr;
    }
    r["release"] = OkInput::releaseComboName();
    // WHAT THE DEVICE IS SAYING, whether or not the application may see
    // it: what is down now, and what has been pressed lately.
    //
    // Here because an agent cannot press a key, so when a combo does
    // not fire the only way to tell a key that never arrived from a
    // match that is wrong is to ask the engine. It found one in a
    // single reading -- macOS never delivers Escape while Control is
    // held -- after three rounds of guessing at it.
    OkInput *in = OkCore::getInput();
    if (in != nullptr) {
      json down = json::array();
      for (int k = 0; k < OK_KEY_COUNT; k++) {
        if (in->isPhysicalKeyDown(static_cast<OkKey>(k))) {
          down.push_back(OkKeys::getKeyName(static_cast<OkKey>(k)));
        }
      }
      json                                    recent = json::array();
      const std::vector<OkInput::OkKeyPress> &hist   = in->recentPresses();
      for (size_t i = 0; i < hist.size(); i++) {
        json one;
        one["key"]     = OkKeys::getKeyName(hist[i].key);
        one["with"]    = modifierNames(hist[i].mods);
        one["ago_sec"] = glfwGetTime() - hist[i].when;
        recent.push_back(one);
      }
      r["device"] = {{"keys_down", down}, {"recent_presses", recent}};
    }
    return r;
  }

  // The six numbers the `view` tool takes and reproduces: the avatar position
  // (x,y,z, in the world, wherever the avatar is attached) and the orbit
  // camera angle (yaw_deg, pitch_deg, distance). Pass this object straight
  // back to `view` to restore the exact viewpoint. Loop thread.
  json viewJson() {
    json      v;
    OkAvatar *avatar = OkCore::getActiveAvatar();
    OkObject *obj    = avatar ? avatar->getControlledObject() : nullptr;
    if (obj != nullptr) {
      OkPoint p = obj->getPosition();
      v["x"]    = p.x();
      v["y"]    = p.y();
      v["z"]    = p.z();
    }
    // Reflect the active camera (identified by name): orbit cameras report
    // yaw/pitch/distance, overhead/fixed ones report their view distance.
    OkCamera *cam = OkCore::getCamera();
    if (cam != nullptr) {
      v["camera"] = cam->getName();
      if (cam->isOrbit()) {
        v["yaw_deg"]   = cam->orbitYawDeg();
        v["pitch_deg"] = cam->orbitPitchDeg();
        v["distance"]  = cam->orbitDistance();
      } else {
        v["distance"] = cam->viewDistance();
      }
    }
    return v;
  }

  // MCP tool-result builders.
  json textContent(const std::string &t) {
    return json{{"type", "text"}, {"text", t}};
  }
  json textResult(const std::string &t) {
    return json{{"content", json::array({textContent(t)})}, {"isError", false}};
  }
  json errorResult(const std::string &t) {
    return json{{"content", json::array({textContent(t)})}, {"isError", true}};
  }
  json imageResult(const std::string &base64Png) {
    json image;
    image["type"]     = "image";
    image["data"]     = base64Png;
    image["mimeType"] = "image/png";
    return json{{"content", json::array({image})}, {"isError", false}};
  }

  // ---------------------------------------------------------------------------
  // Reaching the loop
  // ---------------------------------------------------------------------------

  /**
   * @brief Runs fn on the engine loop thread (where the GL context lives)
   *        through the registry's queue, and returns its JSON result.
   *
   * Every built-in runs on the request thread, because it waits or sleeps
   * between loop calls of its own, and reaches the loop only through
   * here. A call that did not start -- no server is serving any more, it
   * timed out, or the loop has stopped and the registry refuses work from
   * any thread but the loop's -- never runs, and says so. What fn throws
   * becomes an {"error"} answer on the loop side, so it never travels back up
   * to the request thread as an exception.
   *
   * Callers test the answer with loopFailed(): any object carrying an
   * "error" -- the ones above or one fn returned itself -- is reported to
   * the agent as an isError result.
   */
  json onLoop(const std::function<json()> &fn) {
    if (servingServers.load() <= 0) {
      json r;
      r["error"] = "did not run: the MCP server has stopped";
      return r;
    }
    std::shared_ptr<json> result = std::make_shared<json>();
    // The analyzer loses track of the copy of fn the closure owns inside
    // libc++'s std::function and reports it as leaked; it is not.
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
    bool ran = OkMcp::runOnLoop([fn, result] {
      try {
        *result = fn();
      } catch (const std::exception &e) {
        (*result) = json::object();
        (*result)["error"] =
            std::string("exception on loop thread: ") + e.what();
      } catch (...) {
        (*result)          = json::object();
        (*result)["error"] = "exception on loop thread";
      }
    });
    if (!ran) {
      json r;
      r["error"] = "did not run: the loop did not start it in time (is the "
                   "app rendering?), or it has stopped";
      return r;
    }
    return *result;
  }

  // Whether a loop answer is a failure: an object carrying an "error".
  bool loopFailed(const json &answer) {
    return answer.is_object() && answer.contains("error") &&
           answer["error"].is_string();
  }

  // The tool error for a failed loop answer.
  json loopError(const std::string &tool, const json &answer) {
    return errorResult(tool + ": " + answer["error"].get<std::string>());
  }

  // A crop of the frame, in framebuffer pixels from the top left.
  struct FrameRegion {
    bool has;
    int  x;
    int  y;
    int  width;
    int  height;
  };

  /**
   * @brief Capture the back buffer as a PNG, optionally cropped and shrunk.
   *
   * Only the read-back runs on the loop thread; the crop, the shrink and
   * the encoding run here, on the request thread, so a capture costs the
   * frame no more than the copy. maxPixels (0 for none) refuses an image
   * larger than that, before it is encoded.
   *
   * @return false with why filled when nothing could be captured.
   */
  bool capturePng(std::vector<unsigned char> &png, int &widthOut,
                  int &heightOut, const FrameRegion &region, int maxSide,
                  double maxPixels, std::string &why) {
    std::shared_ptr<std::vector<unsigned char>> px =
        std::make_shared<std::vector<unsigned char>>();
    std::shared_ptr<std::pair<int, int>> wh =
        std::make_shared<std::pair<int, int>>(0, 0);
    json meta = onLoop([px, wh]() -> json {
      GLFWwindow *window = OkCore::getWindow();
      if (window == nullptr) {
        return json{{"ok", false}};
      }
      int width  = 0;
      int height = 0;
      glfwGetFramebufferSize(window, &width, &height);
      if (width <= 0 || height <= 0) {
        return json{{"ok", false}};
      }
      px->resize(static_cast<size_t>(width) * height * 4);
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadBuffer(GL_BACK);
      glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, px->data());
      // OpenGL origin is bottom-left; PNG expects top-left, so flip rows.
      OkMcpImage::flipRows(*px, width, height);
      wh->first  = width;
      wh->second = height;
      return json{{"ok", true}};
    });
    if (!meta.value("ok", false)) {
      why = meta.contains("error") && meta["error"].is_string()
                ? meta["error"].get<std::string>()
                : std::string("capture failed");
      return false;
    }
    int width  = wh->first;
    int height = wh->second;
    if (region.has) {
      std::vector<unsigned char> cut;
      if (!OkMcpImage::crop(*px, width, height, region.x, region.y,
                            region.width, region.height, cut)) {
        why = "region is outside the " + std::to_string(width) + "x" +
              std::to_string(height) + " frame";
        return false;
      }
      px->swap(cut);
      width  = region.width;
      height = region.height;
    }
    int    longest = width > height ? width : height;
    double factor  = (maxSide > 0 && longest > maxSide)
                         ? static_cast<double>(maxSide) / longest
                         : 1.0;
    if (maxPixels > 0.0 && (width * factor) * (height * factor) > maxPixels) {
      why = "a " + std::to_string(width) + "x" + std::to_string(height) +
            " image is too large (limit 16 Mpx); use a smaller region or "
            "max_size";
      return false;
    }
    std::vector<unsigned char> shown;
    OkMcpImage::fitInside(*px, width, height, maxSide, shown, widthOut,
                          heightOut);
    if (widthOut < 1 || heightOut < 1) {
      why = "could not resize the capture";
      return false;
    }
    if (!OkMcpImage::encodePng(shown, widthOut, heightOut, png)) {
      why = "PNG encoding failed";
      return false;
    }
    return true;
  }

  // ---------------------------------------------------------------------------
  // Built-in tools
  //
  // Each one runs on the request thread with arguments the registry has
  // already checked against its schema in toolList(): unknown arguments,
  // required ones, types and enums are refused before it is called.
  //
  // Unknown arguments matter most. Before anything enforced the schemas'
  // `additionalProperties: false`, an unknown argument was dropped and the
  // tool went ahead with what was left, which looks like success: a
  // `console` call with a misspelt argument became a `console` call with
  // none, a request for the list of command names, so it returned a tidy
  // list and the command never ran. It cost a session before anyone
  // noticed the app was not doing as it was told.
  // ---------------------------------------------------------------------------

  json viewFrameTool(const json &args) {
    FrameRegion region;
    region.has    = args.contains("region");
    region.x      = 0;
    region.y      = 0;
    region.width  = 0;
    region.height = 0;
    if (region.has) {
      // The registry checks the region is an object, not what is in it.
      std::string why = okMcpReadRegion("view_frame", args["region"], region.x,
                                        region.y, region.width, region.height);
      if (!why.empty()) {
        return errorResult(why);
      }
    }
    int maxSize = 0;
    if (args.contains("max_size") &&
        !okMcpReadIntAtLeast(args["max_size"], 0, maxSize)) {
      return errorResult("view_frame: max_size must be 0 or more");
    }
    std::vector<unsigned char> png;
    int                        w = 0;
    int                        h = 0;
    std::string                why;
    if (!capturePng(png, w, h, region, maxSize, kMaxShownPixels, why)) {
      return errorResult("view_frame: " + why);
    }
    return imageResult(OkMcpImage::base64(png));
  }

  json screenshotTool(const json &args) {
    std::string path =
        args.value("path", std::string("okinawa-screenshot.png"));
    FrameRegion whole;
    whole.has    = false;
    whole.x      = 0;
    whole.y      = 0;
    whole.width  = 0;
    whole.height = 0;
    std::vector<unsigned char> png;
    int                        w = 0;
    int                        h = 0;
    std::string                why;
    // The whole frame at full size: this one is for a person to open.
    if (!capturePng(png, w, h, whole, 0, 0.0, why)) {
      return errorResult("screenshot: " + why);
    }
    std::ofstream out(path.c_str(), std::ios::binary);
    if (!out) {
      return errorResult("screenshot: cannot open file: " + path);
    }
    out.write(reinterpret_cast<const char *>(png.data()),
              static_cast<std::streamsize>(png.size()));
    out.close();
    return textResult("wrote " + std::to_string(png.size()) + " bytes (" +
                      std::to_string(w) + "x" + std::to_string(h) + ") to " +
                      path);
  }

  json consoleTool(const json &args) {
    if (!args.contains("line")) {
      json r = onLoop([]() -> json {
        std::vector<std::string> names = OkConsole::getCommandNames();
        json                     list  = json::array();
        for (size_t i = 0; i < names.size(); i++) {
          list.push_back(names[i]);
        }
        return json{{"commands", list}};
      });
      if (loopFailed(r)) {
        return loopError("console", r);
      }
      return textResult(r.dump(2));
    }
    std::string line = args.value("line", std::string());
    json        r    = onLoop([line]() -> json {
      // The count of lines ever printed brackets the command's own
      // answer; the scrollback is trimmed, so line indices would not.
      unsigned long before = OkConsole::getPrintedCount();
      OkConsole::execute(line);
      unsigned long produced = OkConsole::getPrintedCount() - before;
      // The first of those lines is the echoed "> line", not output.
      std::vector<std::string> tail =
          OkConsole::getOutputTail(static_cast<int>(produced));
      json out = json::array();
      for (size_t i = 1; i < tail.size(); i++) {
        out.push_back(tail[i]);
      }
      return json{{"line", line}, {"output", out}};
    });
    if (loopFailed(r)) {
      return loopError("console", r);
    }
    return textResult(r.dump(2));
  }

  // Until the injected pointer has delivered everything asked of it. A
  // press is held back until the pointer has been seen where it is for
  // OkInjectedPointer::SETTLE_FRAMES frames, and what follows waits
  // behind it, so the next step of a gesture -- the hold of a click, the
  // report of where the pointer ended -- starts from what the
  // application has actually been shown.
  json awaitPointer() {
    json answer = json::object();
    for (long waited = 0; waited < kPointerWaitMs; waited += kDragStepMs) {
      answer = onLoop([]() -> json {
        OkInput *input = OkCore::getInput();
        json     out;
        out["pending"] = input != nullptr && input->injectedPointerPending();
        return out;
      });
      if (loopFailed(answer) || !answer.value("pending", false)) {
        return answer;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(kDragStepMs));
    }
    return answer;
  }

  json mouseTool(const json &args) {
    // THE FRAME EVERYTHING IS IN.
    //
    // The numbers arrive in the pixels `get_state` reports and a
    // screenshot is made of -- the framebuffer -- and an interface
    // is laid out in the window's own, which on a screen with more
    // pixels than points is half as many. Converted here, once, so
    // that a place read off an image can be handed back without the
    // caller knowing anything about the display it was drawn on.
    json scale = onLoop([]() -> json {
      GLFWwindow *win = OkCore::getWindow();
      int         fbW = 0;
      int         fbH = 0;
      int         wW  = 0;
      int         wH  = 0;
      if (win != nullptr) {
        glfwGetFramebufferSize(win, &fbW, &fbH);
        glfwGetWindowSize(win, &wW, &wH);
      }
      json out;
      out["scale"] = (fbW > 0) ? static_cast<double>(wW) / fbW : 1.0;
      return out;
    });
    if (loopFailed(scale)) {
      return loopError("mouse", scale);
    }
    double toLogical = scale.value("scale", 1.0);
    json   step;
    // Read here, on the request thread, and handed over as plain
    // values: what runs on the loop must not be holding a json.
    std::string action = args.value("action", std::string());
    std::string button = args.value("button", std::string("left"));
    int         which  = 0;
    if (button == "right") {
      which = 1;
    } else if (button == "middle") {
      which = 2;
    }
    bool   haveXY  = args.contains("x") && args.contains("y");
    double x       = args.value("x", 0.0) * toLogical;
    double y       = args.value("y", 0.0) * toLogical;
    double dx      = args.value("dx", 0.0) * toLogical;
    double dy      = args.value("dy", 0.0) * toLogical;
    double toX     = args.value("to_x", 0.0) * toLogical;
    double toY     = args.value("to_y", 0.0) * toLogical;
    double notches = args.value("notches", 0.0);
    int    steps   = std::max(1, static_cast<int>(args.value("steps", 12.0)));

    if (action == "move") {
      step = onLoop([haveXY, x, y, dx, dy]() -> json {
        OkInput *input = OkCore::getInput();
        if (haveXY) {
          input->injectPointerTo(x, y);
        } else {
          input->injectPointerBy(dx, dy);
        }
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
    } else if (action == "down" || action == "up") {
      bool down = action == "down";
      step      = onLoop([which, down, haveXY, x, y]() -> json {
        OkInput *input = OkCore::getInput();
        if (haveXY) {
          input->injectPointerTo(x, y);
        }
        input->injectPointerButton(which, down);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
    } else if (action == "click") {
      // Down and up, a few frames apart: an interface that never sees
      // the button held does not see a click at all.
      step = onLoop([which, haveXY, x, y]() -> json {
        OkInput *input = OkCore::getInput();
        if (haveXY) {
          input->injectPointerTo(x, y);
        }
        input->injectPointerButton(which, true);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
      // The press goes down a couple of frames after the move (see
      // awaitPointer); the hold is counted from when it does.
      step = awaitPointer();
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(kClickHoldMs));
      step = onLoop([which]() -> json {
        OkCore::getInput()->injectPointerButton(which, false);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
    } else if (action == "drag") {
      // In steps, with the button held: a drag delivered in one jump
      // is a gesture whose middle nothing sees, and half of what an
      // interface does with a drag is done while it is happening.
      step = onLoop([which, haveXY, x, y]() -> json {
        OkInput *input = OkCore::getInput();
        if (haveXY) {
          input->injectPointerTo(x, y);
        }
        input->injectPointerButton(which, true);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
      // Pressed where it starts before it moves at all.
      step = awaitPointer();
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
      for (int i = 1; i <= steps; i++) {
        double f  = static_cast<double>(i) / steps;
        double px = x + (toX - x) * f;
        double py = y + (toY - y) * f;
        step      = onLoop([px, py]() -> json {
          OkCore::getInput()->injectPointerTo(px, py);
          return json::object();
        });
        if (loopFailed(step)) {
          return loopError("mouse", step);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kDragStepMs));
      }
      step = onLoop([which]() -> json {
        OkCore::getInput()->injectPointerButton(which, false);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
    } else if (action == "wheel") {
      step = onLoop([notches, haveXY, x, y]() -> json {
        OkInput *input = OkCore::getInput();
        if (haveXY) {
          input->injectPointerTo(x, y);
        }
        input->injectPointerWheel(notches);
        return json::object();
      });
      if (loopFailed(step)) {
        return loopError("mouse", step);
      }
    } else {
      return errorResult("unknown mouse action: " + action);
    }

    step = awaitPointer();
    if (loopFailed(step)) {
      return loopError("mouse", step);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(kPoseSettleMs));
    json where = onLoop([toLogical]() -> json {
      double px = 0.0;
      double py = 0.0;
      OkCore::getInput()->injectedPointer(&px, &py);
      json at;
      at["x"] = toLogical > 0.0 ? px / toLogical : px;
      at["y"] = toLogical > 0.0 ? py / toLogical : py;
      return at;
    });
    if (loopFailed(where)) {
      return loopError("mouse", where);
    }
    return textResult(action + " done, pointer at " + where.dump());
  }

  // What press_key and press_keys share: hold the named keys, and the
  // modifiers with them, for duration_ms, then report the camera pose.
  json pressKeysBody(const std::string              &tool,
                     const std::vector<std::string> &names, const json &args) {
    std::vector<OkKey> keys;
    for (size_t i = 0; i < names.size(); i++) {
      OkKey key = OkKeys::fromName(names[i]);
      if (key == OK_KEY_UNKNOWN) {
        return errorResult(tool + ": unknown key: " + names[i]);
      }
      keys.push_back(key);
    }
    // The registry has checked every modifier is one of the four names,
    // and OkKeys knows each of them as its left-hand key.
    std::vector<OkKey> mods;
    if (args.contains("modifiers")) {
      for (size_t i = 0; i < args["modifiers"].size(); i++) {
        mods.push_back(
            OkKeys::fromName(args["modifiers"][i].get<std::string>()));
      }
    }
    double durationMs = args.value("duration_ms", kDefaultHoldMs);
    double seconds    = durationMs / kMsPerSecond;
    json   held       = onLoop([keys, mods, seconds]() -> json {
      OkInput *input = OkCore::getInput();
      if (input == nullptr) {
        // No engine (or one that has gone): nothing would receive them.
        json r;
        r["error"] = "no input to press keys on (the engine is not running)";
        return r;
      }
      // Modifiers first, so they are already down when the keys arrive,
      // and held for as long as the keys are.
      for (size_t i = 0; i < mods.size(); i++) {
        input->injectKey(mods[i], seconds);
      }
      for (size_t i = 0; i < keys.size(); i++) {
        input->injectKey(keys[i], seconds);
      }
      return json::object();
    });
    if (loopFailed(held)) {
      return loopError(tool, held);
    }
    // Let the loop apply the held keys over its frames, then read the pose.
    std::this_thread::sleep_for(std::chrono::milliseconds(
        static_cast<long>(durationMs) + kPoseSettleMs));
    json pose = onLoop([]() -> json { return cameraPoseJson(); });
    // A pose that only says there is no camera is still a success: the keys
    // were held. Only a call the loop never ran, or one that threw, fails.
    if (loopFailed(pose)) {
      std::string why = pose["error"].is_string()
                            ? pose["error"].get<std::string>()
                            : std::string();
      if (why.compare(0, 11, "did not run") == 0 ||
          why.compare(0, 24, "exception on loop thread") == 0) {
        return loopError(tool, pose);
      }
    }
    return textResult("held keys for " +
                      std::to_string(static_cast<long>(durationMs)) + "ms\n" +
                      pose.dump(2));
  }

  json pressKeyTool(const json &args) {
    std::vector<std::string> names;
    names.push_back(args.value("key", std::string()));
    return pressKeysBody("press_key", names, args);
  }

  json pressKeysTool(const json &args) {
    std::vector<std::string> names;
    if (args.contains("keys") && args["keys"].is_array()) {
      for (size_t i = 0; i < args["keys"].size(); i++) {
        names.push_back(args["keys"][i].get<std::string>());
      }
    }
    return pressKeysBody("press_keys", names, args);
  }

  json quitTool(const json & /*args*/) {
    // Asked for on the loop thread like everything else, so the flag
    // is set between frames rather than in the middle of one. The
    // result is returned first and written by the HTTP thread while
    // the loop is on its way out.
    json asked = onLoop([]() -> json {
      OkCore::askForExit();
      json ok;
      ok["closing"] = true;
      return ok;
    });
    if (asked.contains("error")) {
      return errorResult("quit: " + asked["error"].get<std::string>());
    }
    return textResult("closing");
  }

  json viewTool(const json &args) {
    // Every optional field is read here, on the request thread, and
    // handed over as plain values. The other commands already do this;
    // this one used to capture the whole request json and look inside
    // it on the render thread, which put the parsing inside the frame
    // and gave the closure a json member -- and a closure holding a
    // json cannot be moved without the move being able to throw.
    // Types are checked before anything is read. The registry checks
    // them first now, against the schema; these stay as a second guard,
    // because nlohmann's accessors throw on a mismatch and a throw here
    // would only come back as a bare exception message.
    static const std::array<const char *, 6> NUMBER_FIELDS = {
        "x", "y", "z", "yaw_deg", "pitch_deg", "distance",
    };
    for (const char *const field : NUMBER_FIELDS) {
      if (args.contains(field) && !args[field].is_number()) {
        return errorResult(std::string("view: ") + field + " must be a number");
      }
    }
    if (args.contains("camera") && !args["camera"].is_string()) {
      return errorResult("view: camera must be a string");
    }

    std::string camName   = args.value("camera", std::string());
    bool        hasCam    = args.contains("camera");
    bool        hasX      = args.contains("x");
    bool        hasY      = args.contains("y");
    bool        hasZ      = args.contains("z");
    double      wantX     = args.value("x", 0.0);
    double      wantY     = args.value("y", 0.0);
    double      wantZ     = args.value("z", 0.0);
    bool        hasYaw    = args.contains("yaw_deg");
    bool        hasPitch  = args.contains("pitch_deg");
    bool        hasDist   = args.contains("distance");
    double      wantYaw   = args.value("yaw_deg", 0.0);
    double      wantPitch = args.value("pitch_deg", 0.0);
    double      wantDist  = args.value("distance", 0.0);

    json out = onLoop([camName, hasCam, hasX, hasY, hasZ, wantX, wantY, wantZ,
                       hasYaw, hasPitch, hasDist, wantYaw, wantPitch,
                       wantDist]() -> json {
      // Optional camera selection by name (see get_state.cameras). The
      // tool then drives the active camera -- it no longer force-switches
      // to the orbit camera, so an overhead workflow keeps its framing.
      int idx = -1;
      if (hasCam) {
        idx = OkCore::findCamera(camName);
        if (idx < 0) {
          json e;
          e["error"] = "unknown camera: " + camName;
          return e;
        }
      }
      // SAYS WHEN IT CANNOT. A field with nothing to apply it to used to
      // be dropped, and the answer was the unchanged view, which reads
      // exactly like success. Checked before anything changes, so a
      // refused call leaves the view, and the active camera, as they were.
      OkAvatar *avatar = OkCore::getActiveAvatar();
      OkObject *obj    = avatar ? avatar->getControlledObject() : nullptr;
      if ((hasX || hasY || hasZ) && obj == nullptr) {
        json e;
        e["error"] = "there is no avatar to place; this application "
                     "drives its views through its own tools";
        return e;
      }
      OkCamera *cam = hasCam ? OkCore::getCameraAt(idx) : OkCore::getCamera();
      // The camera named by `camera`, or the active one: the one the
      // call would drive.
      if ((hasYaw || hasPitch || hasDist) && cam == nullptr) {
        json e;
        e["error"] = "there is no camera to drive";
        return e;
      }
      if ((hasYaw || hasPitch) && !cam->isOrbit()) {
        json e;
        e["error"] = "camera " + cam->getName() +
                     " does not orbit, so yaw_deg and pitch_deg do nothing "
                     "here (it takes distance)";
        return e;
      }
      if (hasCam) {
        OkCore::switchCamera(idx);
        cam = OkCore::getCamera();
      }
      if (obj != nullptr && (hasX || hasY || hasZ)) {
        // Whatever the caller left out keeps the value it has now,
        // which is only knowable here, on the loop thread. World values,
        // the ones viewJson reports, so a view passed back is the same.
        OkPoint p = obj->getPosition();
        obj->setWorldPosition(
            OkPoint(hasX ? static_cast<float>(wantX) : p.x(),
                    hasY ? static_cast<float>(wantY) : p.y(),
                    hasZ ? static_cast<float>(wantZ) : p.z()));
      }
      if (cam != nullptr) {
        if (cam->isOrbit() && (hasYaw || hasPitch || hasDist)) {
          float yaw = hasYaw ? static_cast<float>(wantYaw) : cam->orbitYawDeg();
          float pitch =
              hasPitch ? static_cast<float>(wantPitch) : cam->orbitPitchDeg();
          float dist =
              hasDist ? static_cast<float>(wantDist) : cam->orbitDistance();
          cam->setOrbit(yaw, pitch, dist);
        } else if (!cam->isOrbit() && hasDist) {
          cam->setViewDistance(static_cast<float>(wantDist));
        }
        cam->updateForTarget(obj,
                             0.0f);  // apply now; returned view is current
      }
      return viewJson();
    });
    if (loopFailed(out)) {
      return loopError("view", out);
    }
    return textResult(out.dump(2));
  }

  json setItemVisibleTool(const json &args) {
    std::string itemName = args.value("name", std::string());
    bool        vis      = args.value("visible", true);
    bool        prefix   = args.value("prefix", false);
    json        r        = onLoop([itemName, vis, prefix]() -> json {
      OkSceneHandler *sh    = OkCore::getSceneHandler();
      OkScene        *scene = (sh != nullptr) ? sh->getCurrentScene() : nullptr;
      if (scene == nullptr) {
        return json{{"error", "no current scene"}};
      }
      if (prefix) {
        std::vector<OkItem *> items = scene->findItems(itemName);
        for (size_t i = 0; i < items.size(); i++) {
          items[i]->setVisible(vis);
        }
        return json{{"changed", static_cast<int>(items.size())}};
      }
      OkItem *it = scene->findItem(itemName);
      if (it == nullptr) {
        return json{{"error", "item not found: " + itemName}};
      }
      it->setVisible(vis);
      return json{{"changed", 1}};
    });
    if (loopFailed(r)) {
      return loopError("set_item_visible", r);
    }
    return textResult(r.dump(2));
  }

  json getPerformanceTool(const json &args) {
    bool wantSamples = args.contains("samples") &&
                       args["samples"].is_boolean() &&
                       args["samples"].get<bool>();
    json out         = onLoop([wantSamples]() -> json {
      json  r;
      int   count  = 0;
      float lo     = 0.0f;
      float hi     = 0.0f;
      float mean   = 0.0f;
      float median = 0.0f;
      OkGuiStats::getSummary(count, lo, hi, mean, median);
      r["count"] = count;
      if (count == 0) {
        r["note"] = "no frames recorded yet";
        return r;
      }
      r["frame_ms"] = {
          {"min", lo},
          {"max", hi},
          {"mean", mean},
          {"median", median},
      };
      const float perSecond = static_cast<float>(kMsPerSecond);
      const float fpsMin    = hi > 0.0f ? perSecond / hi : 0.0f;
      const float fpsMax    = lo > 0.0f ? perSecond / lo : 0.0f;
      const float fpsMean   = mean > 0.0f ? perSecond / mean : 0.0f;
      const float fpsMedian = median > 0.0f ? perSecond / median : 0.0f;
      r["fps"]              = {
          {"min", fpsMin},
          {"max", fpsMax},
          {"mean", fpsMean},
          {"median", fpsMedian},
      };
      // The mean sits below the median when long frames are dragging
      // it down, which is what a hitch looks like in a summary.
      r["hitching"] = mean > median * kHitchRatio;
      // CPU time spent issuing the draws, measured before the swap.
      // Where the platform enforces vsync every frame with budget to
      // spare reads as one refresh interval, so frame_ms cannot say
      // whether a change cost anything; this can.
      int   dc      = 0;
      float dlo     = 0.0f;
      float dhi     = 0.0f;
      float dmean   = 0.0f;
      float dmedian = 0.0f;
      OkGuiStats::getDrawSummary(dc, dlo, dhi, dmean, dmedian);
      if (dc > 0) {
        r["draw_ms"] = {
            {"min", dlo},
            {"max", dhi},
            {"mean", dmean},
            {"median", dmedian},
        };
      }
      if (wantSamples) {
        const std::vector<float> &h   = OkGuiStats::getHistory();
        json                      arr = json::array();
        for (size_t i = 0; i < h.size(); i++) {
          arr.push_back(h[i]);
        }
        r["samples_ms"] = arr;
      }
      return r;
    });
    if (loopFailed(out)) {
      return loopError("get_performance", out);
    }
    return textResult(out.dump(2));
  }

  json configTool(const json &args) {
    std::string key    = args.contains("key") && args["key"].is_string()
                             ? args["key"].get<std::string>()
                             : std::string();
    std::string prefix = args.contains("prefix") && args["prefix"].is_string()
                             ? args["prefix"].get<std::string>()
                             : std::string();
    bool        hasVal = args.contains("value") && args["value"].is_string();
    std::string val = hasVal ? args["value"].get<std::string>() : std::string();
    json        out = onLoop([key, prefix, hasVal, val]() -> json {
      json r;
      if (key.empty()) {
        std::vector<std::string> keys = OkConfig::getKeysWithPrefix(prefix);
        json                     m    = json::object();
        for (size_t i = 0; i < keys.size(); i++) {
          m[keys[i]] = OkConfig::getValueAsString(keys[i]);
        }
        r["keys"] = m;
        return r;
      }
      if (!OkConfig::hasKey(key)) {
        r["error"] = "no such key: " + key;
        return r;
      }
      if (hasVal) {
        // Respects the key's existing type, exactly as the console's
        // `set` does: a float key stays a float even when the text
        // has no decimal point.
        OkConfig::setFromString(key, val);
      }
      r["key"]   = key;
      r["value"] = OkConfig::getValueAsString(key);
      return r;
    });
    if (loopFailed(out)) {
      return loopError("config", out);
    }
    return textResult(out.dump(2));
  }

  json inputTool(const json &args) {
    bool hasEnabled = args.contains("enabled") && args["enabled"].is_boolean();
    bool enabled    = hasEnabled && args["enabled"].get<bool>();
    bool hasSeconds = args.contains("seconds") && args["seconds"].is_number();
    double seconds  = hasSeconds ? args["seconds"].get<double>()
                                 : OkInput::BLOCK_DEFAULT_SECONDS;
    json   out      = onLoop([hasEnabled, enabled, seconds]() -> json {
      if (hasEnabled) {
        if (enabled) {
          OkCore::setIgnoreUserInput(false);
        } else {
          OkCore::blockUserInput(seconds);
        }
      }
      return inputStateJson();
    });
    if (loopFailed(out)) {
      return loopError("input", out);
    }
    return textResult(out.dump(2));
  }

  json getStateTool(const json & /*args*/) {
    // The report travels under "state": with no camera it carries an
    // "error" of its own ("no active camera"), which is part of the report,
    // not a failed call -- loopFailed must only see the loop's own errors.
    json answer = onLoop([]() -> json {
      json s    = cameraPoseJson();
      s["view"] = viewJson();  // the six numbers to pass back to `view`

      GLFWwindow *window = OkCore::getWindow();
      int         w      = 0;
      int         h      = 0;
      if (window != nullptr) {
        glfwGetFramebufferSize(window, &w, &h);
      }
      s["window"]       = {{"width", w}, {"height", h}};
      s["camera_count"] = OkCore::getCameraCount();
      json camNames     = json::array();
      for (int ci = 0; ci < OkCore::getCameraCount(); ci++) {
        OkCamera *cc = OkCore::getCameraAt(ci);
        camNames.push_back(cc != nullptr ? cc->getName() : "");
      }
      s["cameras"] = camNames;  // registered camera names (view's `camera`)
      s["fps"]     = measuredFps;

      OkSceneHandler *handler = OkCore::getSceneHandler();
      OkScene        *scene   = handler ? handler->getCurrentScene() : nullptr;
      s["scene"]              = {
          {"object_count", scene ? scene->getObjectCount() : 0},
          {"frustum_culled", OkFrustum::getCulledCount()},
      };
      // Whether the person at the window can drive: an agent about to
      // say it has handed the app back can read it here first.
      s["input"] = inputStateJson();
      // The application's own sections (OkMcp::registerState). Their
      // names cannot be any of the keys above: the registry refuses them.
      json sections = json::parse(OkMcp::stateJson(), nullptr, false);
      if (sections.is_object()) {
        for (json::iterator it = sections.begin(); it != sections.end(); ++it) {
          s[it.key()] = it.value();
        }
      }
      return json{{"state", s}};
    });
    if (loopFailed(answer)) {
      return loopError("get_state", answer);
    }
    json state      = answer["state"];
    state["memory"] = {{"resident_mb", residentMb()}};
    return textResult(state.dump(2));
  }

  // The `modifiers` property press_key and press_keys share.
  json modifiersSchema() {
    json mod;
    mod["type"]  = "array";
    mod["items"] = {
        {"type", "string"},
        {"enum", json::array({"ctrl", "shift", "alt", "super"})},
    };
    mod["description"] = "Modifier keys held for the same time as the keys.";
    return mod;
  }

  // The catalogue of built-in tools, kept as data: name, description and
  // input schema, registered as they are by registerBuiltins.
  json toolList() {
    json tools = json::array();

    json viewFrame;
    viewFrame["name"] = "view_frame";
    viewFrame["description"] =
        "Capture the current rendered frame and return it as a PNG image, so "
        "the agent can visually inspect what is on screen. `region` crops it "
        "and `max_size` shrinks it (box filter); images above 16 Mpx are "
        "refused.";
    // A JSON schema written as nested literals, like every schema in this
    // list: trailing commas would make clang-format put each brace of it on
    // a line of its own.
    // NOLINTBEGIN(readability-trailing-comma)
    viewFrame["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"region",
           {{"type", "object"},
            {"description",
             "x, y, width, height in framebuffer pixels (the size get_state "
             "reports under `window`), origin top left."},
            {"properties",
             {{"x", {{"type", "integer"}}},
              {"y", {{"type", "integer"}}},
              {"width", {{"type", "integer"}}},
              {"height", {{"type", "integer"}}}}}}},
          {"max_size",
           {{"type", "integer"},
            {"description", "Longest side of the returned image; a larger "
                            "capture is shrunk to fit. 0 or omitted keeps "
                            "it as it is."}}}}},
        {"additionalProperties", false}};
    // NOLINTEND(readability-trailing-comma)
    tools.push_back(viewFrame);

    json screenshot;
    screenshot["name"] = "screenshot";
    screenshot["description"] =
        "Capture the current frame and write it to a PNG file on disk (for a "
        "human to open). Returns the file path.";
    screenshot["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"path",
           {{"type", "string"},
            {"description", "Output file path (default: okinawa-screenshot.png "
                            "in the working dir)."}}}}},
        {"additionalProperties", false}};
    tools.push_back(screenshot);

    json pressKey;
    pressKey["name"] = "press_key";
    pressKey["description"] =
        "Hold a key for a duration (movement integrates over frames). W/A/S/D "
        "move, SPACE/T/R/F are actions, 1-9 switch camera, arrows turn. "
        "Every key name OkKeys knows is accepted, in any case (\"Left "
        "Shift\", \"f5\", \"esc\"). `modifiers` are held with the key for "
        "the same time. Returns the resulting camera pose.";
    // Nested schema literals, as above.
    // NOLINTBEGIN(readability-trailing-comma)
    pressKey["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"key",
           {{"type", "string"},
            {"description", "Key name, e.g. W, A, S, D, SPACE, R, 1, UP."}}},
          {"duration_ms",
           {{"type", "number"},
            {"description", "How long to hold the key (default 120)."}}},
          {"modifiers", modifiersSchema()}}},
        {"required", json::array({"key"})},
        {"additionalProperties", false}};
    // NOLINTEND(readability-trailing-comma)
    tools.push_back(pressKey);

    json mouse;
    mouse["name"] = "mouse";
    mouse["description"] =
        "Drive the pointer: move it, press its buttons, drag with one held, "
        "or turn the wheel. EVERYTHING IS IN THE PIXELS `get_state` REPORTS "
        "under `window`, origin at the top left -- the frame a screenshot is "
        "made of, so a place seen in an image can be named here. (An image "
        "that arrived scaled down is still that frame: multiply by "
        "`window.width` over the image's width first.) `move` takes "
        "either an absolute x,y or a relative dx,dy. `drag` moves with a "
        "button held, which is how a view is turned or a piece is aimed. "
        "A press (`click`, `down`, the start of a `drag`) goes down a couple "
        "of frames after the pointer arrives, as a hand's would, so an "
        "interface that reads what is under it from the frames before sees "
        "it there first. The wheel is in notches, positive away from the "
        "hand.";
    mouse["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"action",
           {{"type", "string"},
            {"enum",
             json::array({"move", "down", "up", "click", "drag", "wheel"})},
            {"description", "What to do with the pointer."}}},
          {"x", {{"type", "number"}, {"description", "Where to, in pixels."}}},
          {"y", {{"type", "number"}, {"description", "Where to, in pixels."}}},
          {"dx",
           {{"type", "number"},
            {"description", "How far across, in pixels, from where it is."}}},
          {"dy",
           {{"type", "number"},
            {"description", "How far down, in pixels, from where it is."}}},
          {"to_x",
           {{"type", "number"}, {"description", "Where a drag ends, in px."}}},
          {"to_y",
           {{"type", "number"}, {"description", "Where a drag ends, in px."}}},
          {"button",
           {{"type", "string"},
            {"enum", json::array({"left", "right", "middle"})},
            {"description", "Which button (default left)."}}},
          {"notches",
           {{"type", "number"},
            {"description",
             "Wheel turn, positive away from the hand. One notch is one "
             "step of whatever the application does with it."}}},
          {"steps",
           {{"type", "number"},
            {"description",
             "How many moves a drag is delivered in (default 12). A drag "
             "delivered in one jump is a gesture no interface sees the "
             "middle of."}}}}},
        {"required", json::array({"action"})},
        {"additionalProperties", false}};
    tools.push_back(mouse);

    json pressKeys;
    pressKeys["name"] = "press_keys";
    pressKeys["description"] =
        "Hold several keys at once for a duration (e.g. W and D for diagonal "
        "movement). Takes every key name press_key does, and the same "
        "`modifiers`. Returns the resulting camera pose.";
    // Nested schema literals, as above.
    // NOLINTBEGIN(readability-trailing-comma)
    pressKeys["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"keys", {{"type", "array"}, {"items", {{"type", "string"}}}}},
          {"duration_ms", {{"type", "number"}}},
          {"modifiers", modifiersSchema()}}},
        {"required", json::array({"keys"})},
        {"additionalProperties", false}};
    // NOLINTEND(readability-trailing-comma)
    tools.push_back(pressKeys);

    json view;
    view["name"] = "view";
    view["description"] =
        "THE camera tool -- set the whole viewpoint in one call. Optionally "
        "activates a camera BY NAME (`camera`; get_state lists the registered "
        "names), then places the avatar at x,y,z and drives the active camera: "
        "orbit cameras take yaw_deg/pitch_deg/distance (pitch negative looks "
        "DOWN; ~-89 = top-down); overhead/fixed cameras take just distance "
        "(their height). It never force-switches cameras on its own. All "
        "fields optional; an omitted field keeps its current value. Persistent "
        "(survives input, so the user takes over in the same view). get_state "
        "returns the same values (with the active camera name) under `view` -- "
        "reproduce any viewpoint by passing them straight back. Returns the "
        "resulting view.";
    view["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"camera",
           {{"type", "string"},
            {"description",
             "Camera to activate and drive, by registered name (see "
             "get_state.cameras). Omitted = keep the active camera."}}},
          {"x", {{"type", "number"}}},
          {"y", {{"type", "number"}}},
          {"z", {{"type", "number"}}},
          {"yaw_deg", {{"type", "number"}}},
          {"pitch_deg",
           {{"type", "number"},
            {"description", "Tilt; negative looks down, ~-89 is top-down."}}},
          {"distance",
           {{"type", "number"},
            {"description", "Camera distance back / height, in metres."}}}}},
        {"additionalProperties", false}};
    tools.push_back(view);

    json setVis;
    setVis["name"] = "set_item_visible";
    setVis["description"] =
        "Show/hide scene items by name, to isolate geometry. If prefix=true it "
        "applies to every item whose name starts with `name` (e.g. 'tree_' to "
        "hide every tree at once, or 'tree_oak_' to narrow it further); "
        "otherwise it toggles the single item with that exact name. Returns "
        "how many items changed.";
    setVis["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"name",
           {{"type", "string"},
            {"description", "Item name or, with prefix=true, a name prefix."}}},
          {"visible", {{"type", "boolean"}}},
          {"prefix",
           {{"type", "boolean"},
            {"description", "Match all names starting with `name` (default "
                            "false = exact)."}}}}},
        {"required", json::array({"name", "visible"})},
        {"additionalProperties", false}};
    tools.push_back(setVis);

    json perf;
    perf["name"] = "get_performance";
    perf["description"] =
        "Return the recorded frame-time SERIES, not a single reading: count, "
        "min/max/mean/median in milliseconds, the equivalent fps, and "
        "optionally the raw samples (oldest first). A one-off fps value cannot "
        "tell a real change from a lucky frame, so use this to compare builds "
        "or viewpoints. Also returns `draw_ms`, the CPU time spent issuing the "
        "frame's draws, measured before the swap -- where the platform "
        "enforces vsync (macOS does) every frame with budget to spare reads as "
        "exactly one refresh interval, so frame_ms cannot tell whether a "
        "change cost anything and draw_ms is the number to compare. Samples "
        "are collected whether or not the stats panel is visible.";
    perf["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"samples",
           {{"type", "boolean"},
            {"description",
             "Include the raw per-frame milliseconds (default false)."}}}}},
        {"additionalProperties", false}};
    tools.push_back(perf);

    json config;
    config["name"] = "config";
    config["description"] =
        "Read or write an engine config key at runtime -- the same keys the "
        "console's set/get reach (shadows.*, render.*, graphics.*, and any the "
        "application registers). With no `value` it reads; with one it writes, "
        "converting to the key's existing type. Pass no `key` at all to list "
        "every key matching `prefix`, with its current value. Meant for "
        "bisecting a visual problem: flip one setting, capture, flip it back, "
        "without typing into the console a character at a time.";
    config["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"key",
           {{"type", "string"},
            {"description", "Config key, e.g. shadows.cascades."}}},
          {"value",
           {{"type", "string"}, {"description", "New value; omit to read."}}},
          {"prefix",
           {{"type", "string"},
            {"description", "List every key starting with this instead."}}}}},
        {"additionalProperties", false}};
    tools.push_back(config);

    json console;
    console["name"] = "console";
    console["description"] =
        "Run one console command line, exactly as if it had been typed into "
        "the drop-down console and submitted, and return what it printed. The "
        "console does not need to be open and its open state is left as it was "
        "found. This is the way to drive the console from an agent: press_key "
        "holds one key per call, so `hide sidewalks` that way is fifteen round "
        "trips. Pass no `line` to list the registered command names.";
    console["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"line",
           {{"type", "string"},
            {"description", "Command line, e.g. \"hide sidewalks\" or \"set "
                            "shadows.enabled 0\"."}}}}},
        {"additionalProperties", false}};
    tools.push_back(console);

    json quit;
    quit["name"]        = "quit";
    quit["description"] = "Close the application, the same way its window's "
                          "close button does: the loop stops, the application "
                          "gets its chance to save whatever it keeps between "
                          "sessions, and the process ends. The reply is sent "
                          "before the shutdown starts, and this connection is "
                          "the last one this server will answer.";
    quit["inputSchema"] = {{"type", "object"},
                           {"properties", json::object()},
                           {"additionalProperties", false}};
    tools.push_back(quit);

    json input;
    input["name"] = "input";
    input["description"] =
        "Read or set whether the PERSON at the window can drive the app with "
        "their own keyboard and mouse. With no arguments it reports. "
        "`enabled: false` hands control to this agent alone, so a stray key "
        "cannot move the view under a measurement; `enabled: true` gives it "
        "straight back. A block EXPIRES on its own after `seconds` (default "
        "300, clamped to 1..3600), and the person can always lift it at the "
        "window with the combo the app shows on screen -- an agent must never "
        "leave somebody "
        "locked out of their own window. While blocked, the app says so on "
        "screen. Injected input (press_key, view) is unaffected either way.";
    input["inputSchema"] = {
        {"type", "object"},
        {"properties",
         {{"enabled",
           {{"type", "boolean"},
            {"description",
             "false to take the keyboard, true to give it back"}}},
          {"seconds",
           {{"type", "number"},
            {"description",
             "how long a block lasts before it lifts itself; 0 means no "
             "deadline, which only the launch flag should want"}}}}},
        {"additionalProperties", false}};
    tools.push_back(input);

    json getState;
    getState["name"] = "get_state";
    getState["description"] =
        "Return numeric runtime state: active camera pose, fps, scene object "
        "count, window size and resident memory.";
    getState["inputSchema"] = {{"type", "object"},
                               {"properties", json::object()},
                               {"additionalProperties", false}};
    tools.push_back(getState);

    return tools;
  }

  // The function behind a built-in, by the name toolList() gives it.
  OkMcpRawHandler builtinHandler(const std::string &name) {
    if (name == "view_frame") {
      return viewFrameTool;
    }
    if (name == "screenshot") {
      return screenshotTool;
    }
    if (name == "press_key") {
      return pressKeyTool;
    }
    if (name == "press_keys") {
      return pressKeysTool;
    }
    if (name == "mouse") {
      return mouseTool;
    }
    if (name == "view") {
      return viewTool;
    }
    if (name == "set_item_visible") {
      return setItemVisibleTool;
    }
    if (name == "console") {
      return consoleTool;
    }
    if (name == "config") {
      return configTool;
    }
    if (name == "get_performance") {
      return getPerformanceTool;
    }
    if (name == "quit") {
      return quitTool;
    }
    if (name == "input") {
      return inputTool;
    }
    if (name == "get_state") {
      return getStateTool;
    }
    return OkMcpRawHandler();
  }

  // True when the tool registered under name has this description: a
  // built-in left by an earlier start, rather than the application's own.
  bool registeredAs(const std::string &name, const std::string &description) {
    json list = json::parse(OkMcp::toolsListJson(), nullptr, false);
    if (!list.is_array()) {
      return false;
    }
    for (size_t i = 0; i < list.size(); i++) {
      if (list[i].value("name", std::string()) == name) {
        return list[i].value("description", std::string()) == description;
      }
    }
    return false;
  }

  /**
   * @brief Registers every built-in into the OkMcp registry, then the
   *        engine tools.
   *
   * Every built-in waits or sleeps between loop calls of its own, so it
   * runs on the request thread and reaches the loop via onLoop. A name the
   * application registered first is the application's: it is kept, and
   * the log says which built-in it hides. A built-in already there from an
   * earlier start is left as it is.
   */
  void registerBuiltins() {
    json schemas = toolList();
    for (size_t i = 0; i < schemas.size(); i++) {
      std::string name        = schemas[i]["name"].get<std::string>();
      std::string description = schemas[i]["description"].get<std::string>();
      if (okMcpRegisterRawTool(name, description, schemas[i]["inputSchema"],
                               builtinHandler(name), OkMcpThread::REQUEST)) {
        continue;
      }
      if (!OkMcp::hasTool(name)) {
        OkLogger::error("MCP", "The registry refused the built-in tool " +
                                   name + " (its schema or handler)");
      } else if (!registeredAs(name, description)) {
        std::string why = "The application already registered a tool named ";
        why += name;
        why += "; the built-in ";
        why += name;
        why += " is not available";
        OkLogger::warning("MCP", why);
      }
    }
    OkMcp::registerEngineTools();
  }

  /**
   * @brief Why a port could not be bound, in the notice's words.
   *
   * httplib only says that the bind failed, and errno is long gone by
   * then, so the port is probed again here with the same options: a bind
   * refused with EADDRINUSE means something listens on it, which is the
   * usual reason (another instance of the app) and the one worth naming.
   */
  std::string bindFailure(int port) {
    std::string where = "port " + std::to_string(port);
#ifdef _WIN32
    return "could not listen on " + where + " (in use?)";
#else
    const int kMaxPort = 65535;
    if (port < 1 || port > kMaxPort) {
      return "could not listen on " + where;  // no such TCP port
    }
    int probe = ::socket(AF_INET, SOCK_STREAM, 0);
    if (probe < 0) {
      return "could not listen on " + where;
    }
    int reuse = 1;
    ::setsockopt(probe, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    address.sin_family      = AF_INET;
    address.sin_port        = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int bound =
        ::bind(probe, reinterpret_cast<sockaddr *>(&address), sizeof(address));
    bool inUse = bound != 0 && errno == EADDRINUSE;
    ::close(probe);
    return inUse ? where + " is in use" : "could not listen on " + where;
#endif
  }

  // SO_REUSEADDR only. httplib's default is SO_REUSEPORT where it exists,
  // and with that a second app binds the same port without complaint and
  // the two share its connections: the very silent failure start() is
  // there to report. SO_REUSEADDR still lets a restarted app bind over its
  // own connections left in TIME_WAIT.
  void reuseAddressOnly(socket_t sock) {
    httplib::set_socket_opt(sock, SOL_SOCKET, SO_REUSEADDR, 1);
  }

}  // namespace

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------

struct OkMcpServer::Impl {
  int             port;
  httplib::Server server;
  std::thread     thread;
  // Whether start() succeeded and stop() has not run since.
  bool started;
  // When the last frame was drained, for the measured frame rate.
  double lastFrameTime;
  // Why the last start failed; see startError().
  std::string startError;
};

// ---------------------------------------------------------------------------
// JSON-RPC helpers
// ---------------------------------------------------------------------------

namespace {

  json makeError(const json &id, int code, const std::string &message) {
    json response;
    response["jsonrpc"]          = "2.0";
    response["id"]               = id;
    response["error"]["code"]    = code;
    response["error"]["message"] = message;
    return response;
  }

  json makeResult(const json &id, const json &result) {
    json response;
    response["jsonrpc"] = "2.0";
    response["id"]      = id;
    response["result"]  = result;
    return response;
  }

}  // namespace

// ---------------------------------------------------------------------------
// OkMcpServer
// ---------------------------------------------------------------------------

OkMcpServer::OkMcpServer(int port) {
  _impl                = new Impl();
  _impl->port          = port;
  _impl->started       = false;
  _impl->lastFrameTime = 0.0;
}

OkMcpServer::~OkMcpServer() {
  stop();
  delete _impl;
}

bool OkMcpServer::start() {
  if (_impl->started) {
    return true;
  }
  _impl->server.set_socket_options(reuseAddressOnly);
  _impl->server.Post("/mcp", [](const httplib::Request &req,
                                httplib::Response      &res) {
    json request = json::parse(req.body, nullptr, false);
    if (request.is_discarded() || !request.is_object()) {
      res.set_content(
          makeError(nullptr, kJsonRpcParseError, "parse error").dump(),
          "application/json");
      return;
    }

    json        id     = request.contains("id") ? request["id"] : json(nullptr);
    std::string method = request.value("method", std::string());
    json        params =
        request.contains("params") ? request["params"] : json::object();
    bool isNotification = !request.contains("id");

    if (method == "initialize") {
      json result;
      result["protocolVersion"] =
          params.value("protocolVersion", std::string(kProtocolVersion));
      result["capabilities"]["tools"] = json::object();
      result["serverInfo"]["name"]    = kServerName;
      result["serverInfo"]["version"] = kServerVersion;
      res.set_header("Mcp-Session-Id", "okinawa-mcp");
      res.set_content(makeResult(id, result).dump(), "application/json");
    } else if (method == "ping") {
      res.set_content(makeResult(id, json::object()).dump(),
                      "application/json");
    } else if (method == "tools/list") {
      json result;
      // The registry builds this text from JSON it holds, so it parses;
      // checked anyway, since a throw here would reach httplib.
      json tools      = json::parse(OkMcp::toolsListJson(), nullptr, false);
      result["tools"] = tools.is_array() ? tools : json::array();
      res.set_content(makeResult(id, result).dump(), "application/json");
    } else if (method == "tools/call") {
      // The registry checks the arguments against the tool's schema and
      // turns anything a tool throws into an ordinary tool error. What is
      // left to throw is the request itself -- a name that is not a
      // string, params that are not an object -- and without this that
      // throw reaches httplib, which answers 500 with an empty body: the
      // client is told nothing at all, not even which call failed.
      json result;
      try {
        std::string name = params.value("name", std::string());
        json        args =
            params.contains("arguments") ? params["arguments"] : json::object();
        result = json::parse(OkMcp::dispatch(name, args.dump()));
      } catch (const std::exception &e) {
        result = errorResult(std::string("bad request: ") + e.what());
      }
      res.set_content(makeResult(id, result).dump(), "application/json");
    } else if (isNotification || method.rfind("notifications/", 0) == 0) {
      // A notification is acknowledged and not answered. Both ways of
      // spotting one lead here: no id at all, or a method under the
      // `notifications/` prefix. Testing the prefix later than it used
      // to be tested changes nothing -- no method under it can also be
      // `ping` or `tools/list`.
      res.status = kHttpAccepted;
      res.set_content("", "application/json");
    } else {
      res.set_content(
          makeError(id, kJsonRpcMethodNotFound, "method not found: " + method)
              .dump(),
          "application/json");
    }
  });

  // Bound here, on the calling thread, so a port another app holds is
  // known before this returns instead of being logged later from the
  // server thread while the app carries on as if it were reachable.
  if (!_impl->server.bind_to_port("127.0.0.1", _impl->port)) {
    _impl->startError = bindFailure(_impl->port);
    OkLogger::error("MCP", "Cannot start the MCP server on 127.0.0.1:" +
                               std::to_string(_impl->port) + ": " +
                               _impl->startError);
    return false;
  }
  _impl->startError.clear();
  registerBuiltins();
  _impl->started = true;
  servingServers++;
  _impl->thread = std::thread([this] { _impl->server.listen_after_bind(); });
  // Returns once the server thread accepts, or has given up. Older
  // httplib releases ignore a stop() that comes before the accept loop
  // starts, and the join in stop() would then wait for ever; this one
  // copes, but a start that returns before it is listening is a race
  // whichever release is resolved.
  _impl->server.wait_until_ready();
  return true;
}

const std::string &OkMcpServer::startError() const {
  return _impl->startError;
}

void OkMcpServer::stop() {
  if (_impl == nullptr || !_impl->started) {
    return;
  }
  _impl->started = false;
  // The built-ins first: from here on they refuse to reach the loop. The
  // loop itself is the engine's and is left as it is; OkCore::exit stops
  // it before deleting the server, so the requests waiting for a frame
  // answer at once instead of each waiting out its timeout before the
  // join below can finish.
  servingServers--;
  _impl->server.stop();
  if (_impl->thread.joinable()) {
    _impl->thread.join();
  }
}

void OkMcpServer::frameDrawn() {
  // Track a simple measured frame rate (this runs once per rendered frame).
  double now = glfwGetTime();
  if (_impl->lastFrameTime > 0.0) {
    double dt = now - _impl->lastFrameTime;
    if (dt > 0.0) {
      measuredFps =
          measuredFps * kFpsSmoothing + (1.0 / dt) * (1.0 - kFpsSmoothing);
    }
  }
  _impl->lastFrameTime = now;
}

#endif  // OKINAWA_WITH_MCP
