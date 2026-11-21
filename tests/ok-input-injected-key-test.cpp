#include "okinawa/input/input.hpp"
#include "test-opengl.hpp"
#include <catch2/catch_test_macros.hpp>

// Which keys the agent holds, apart from the person at the keyboard.
//
// An application forwarding injected keys to its own interface (Dear
// ImGui's backend reads the window system, never OkInput) has to tell
// the agent's keys from the person's: forwarding the person's too sends
// every real key twice. isKeyHeldRaw is the two together and
// isPhysicalKeyDown the device alone; isKeyInjected is the agent alone.

namespace {

  // A hidden window of its own: OkInput hooks its callbacks on one.
  GLFWwindow *hiddenWindow() {
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    return glfwCreateWindow(1, 1, "input", nullptr, nullptr);
  }

}  // namespace

TEST_CASE("A key the agent holds reads injected, and only that one",
          "[input][inject]") {
  TestGLFWContext context;
  GLFWwindow     *window = hiddenWindow();
  REQUIRE(window != nullptr);
  {
    OkInput input(window);
    REQUIRE_FALSE(input.isKeyInjected(OK_KEY_W));

    input.injectKey(OK_KEY_W, 10.0);
    REQUIRE(input.isKeyInjected(OK_KEY_W));
    REQUIRE_FALSE(input.isKeyInjected(OK_KEY_A));
    // Without waiting for a frame: it is the agent's hold, not the frame's
    // view of it.
    input.process();
    REQUIRE(input.isKeyInjected(OK_KEY_W));
    REQUIRE(input.isKeyHeldRaw(OK_KEY_W));
    REQUIRE_FALSE(input.isPhysicalKeyDown(OK_KEY_W));
  }
  glfwDestroyWindow(window);
}

TEST_CASE("A hold that has run out is not injected any more",
          "[input][inject]") {
  TestGLFWContext context;
  GLFWwindow     *window = hiddenWindow();
  REQUIRE(window != nullptr);
  {
    OkInput input(window);
    input.injectKey(OK_KEY_SPACE, 0.0);
    REQUIRE_FALSE(input.isKeyInjected(OK_KEY_SPACE));
  }
  glfwDestroyWindow(window);
}

TEST_CASE("A key out of range is never injected", "[input][inject]") {
  TestGLFWContext context;
  GLFWwindow     *window = hiddenWindow();
  REQUIRE(window != nullptr);
  {
    OkInput input(window);
    REQUIRE_FALSE(input.isKeyInjected(OK_KEY_UNKNOWN));
    REQUIRE_FALSE(input.isKeyInjected(OK_KEY_COUNT));
  }
  glfwDestroyWindow(window);
}
