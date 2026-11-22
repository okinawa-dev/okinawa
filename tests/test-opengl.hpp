#ifndef TEST_OPENGL_HPP
#define TEST_OPENGL_HPP

#include "okinawa/core/gl_config.hpp"
#include "okinawa/utils/assets.hpp"
#include <GLFW/glfw3.h>
#include <stdexcept>

/**
 * @brief GLFW, initialised once for the whole test process.
 *
 * Never terminated between test cases, and not at all: on macOS each
 * glfwInit after a glfwTerminate launches Cocoa again inside the same
 * process, and now and then that launch never finishes -- the run hangs
 * in -[NSApplication run] waiting for an event, in whichever case
 * happens to come next. Initialised once, Cocoa is launched once; the
 * process exiting is what cleans up after it.
 *
 * @return false if GLFW could not be initialised.
 */
inline bool testGlfwInitOnce() {
  static bool tried = false;
  static bool ready = false;
  if (!tried) {
    tried = true;
    ready = glfwInit() == GLFW_TRUE;
  }
  return ready;
}

/**
 * @brief The engine's asset root, found once for the whole test process,
 *        so a test that loads the engine's shaders finds them wherever
 *        the binary was started from.
 */
inline void testAssetsOnce() {
  static bool done = false;
  if (!done) {
    done = true;
    OkAssets::initialize();
  }
}

/**
 * @brief Test GLFW context for OpenGL rendering: a hidden window of its
 *        own, created and destroyed with the test case. GLFW itself
 *        outlives every case (see testGlfwInitOnce).
 */
class TestGLFWContext {
public:
  TestGLFWContext() {
    if (!testGlfwInitOnce()) {
      throw std::runtime_error("Failed to initialize GLFW");
    }

    // Hints are global and outlive a window: start from the defaults so
    // whatever an earlier case set does not carry over.
    glfwDefaultWindowHints();
    // Create a hidden window for OpenGL context
    glfwWindowHint(GLFW_SAMPLES, 4);  // 4x antialiasing
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);  // We want OpenGL 4.1
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    // Forward-compatible core context, the same as the engine does (required
    // on macOS, harmless elsewhere).
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);

    window = glfwCreateWindow(1, 1, "Test", nullptr, nullptr);
    if (!window) {
      throw std::runtime_error("Failed to create GLFW window");
    }
    glfwMakeContextCurrent(window);

    // Initialize the OpenGL loader the same way the engine does, so the shader
    // tests get valid GL entry points (on Linux glCreateShader is null until
    // the loader runs). The platform specifics live in okInitGlLoader().
    if (!okInitGlLoader()) {
      glfwDestroyWindow(window);
      throw std::runtime_error("Failed to initialize the OpenGL loader");
    }
    testAssetsOnce();
  }

  ~TestGLFWContext() {
    if (window) {
      glfwMakeContextCurrent(nullptr);
      glfwDestroyWindow(window);
    }
  }

  // One window each: a copy would destroy it twice.
  TestGLFWContext(const TestGLFWContext &)            = delete;
  TestGLFWContext &operator=(const TestGLFWContext &) = delete;

private:
  GLFWwindow *window;
};

#endif  // TEST_OPENGL_HPP
