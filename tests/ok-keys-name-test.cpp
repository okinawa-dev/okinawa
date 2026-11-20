#include "okinawa/input/keys.hpp"
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Keys are found by any spelling of their name", "[keys]") {
  REQUIRE(OkKeys::fromName("A") == OK_KEY_A);
  REQUIRE(OkKeys::fromName("z") == OK_KEY_Z);
  REQUIRE(OkKeys::fromName("7") == OK_KEY_7);
  REQUIRE(OkKeys::fromName("Left Shift") == OK_KEY_LEFT_SHIFT);
  REQUIRE(OkKeys::fromName("left_shift") == OK_KEY_LEFT_SHIFT);
  REQUIRE(OkKeys::fromName("grave accent") == OK_KEY_GRAVE_ACCENT);
  SECTION("The old short names keep working") {
    REQUIRE(OkKeys::fromName("space") == OK_KEY_SPACE);
    REQUIRE(OkKeys::fromName("esc") == OK_KEY_ESCAPE);
    REQUIRE(OkKeys::fromName("return") == OK_KEY_ENTER);
    REQUIRE(OkKeys::fromName("grave") == OK_KEY_GRAVE_ACCENT);
    REQUIRE(OkKeys::fromName("backtick") == OK_KEY_GRAVE_ACCENT);
    REQUIRE(OkKeys::fromName("left") == OK_KEY_LEFT);
    REQUIRE(OkKeys::fromName(".") == OK_KEY_PERIOD);
    REQUIRE(OkKeys::fromName("-") == OK_KEY_MINUS);
    REQUIRE(OkKeys::fromName("period") == OK_KEY_PERIOD);
    REQUIRE(OkKeys::fromName("minus") == OK_KEY_MINUS);
    REQUIRE(OkKeys::fromName("TAB") == OK_KEY_TAB);
    REQUIRE(OkKeys::fromName("Backspace") == OK_KEY_BACKSPACE);
  }
  SECTION("Modifiers by their short names") {
    REQUIRE(OkKeys::fromName("ctrl") == OK_KEY_LEFT_CONTROL);
    REQUIRE(OkKeys::fromName("shift") == OK_KEY_LEFT_SHIFT);
    REQUIRE(OkKeys::fromName("alt") == OK_KEY_LEFT_ALT);
    REQUIRE(OkKeys::fromName("super") == OK_KEY_LEFT_SUPER);
    REQUIRE(OkKeys::fromName("cmd") == OK_KEY_LEFT_SUPER);
  }
  SECTION("Names that squash close to others stay apart") {
    REQUIRE(OkKeys::fromName("Enter") == OK_KEY_ENTER);
    REQUIRE(OkKeys::fromName("Keypad Enter") == OK_KEY_KP_ENTER);
    REQUIRE(OkKeys::fromName("Keypad Subtract") == OK_KEY_KP_SUBTRACT);
    REQUIRE(OkKeys::fromName("Keypad -") == OK_KEY_UNKNOWN);
    REQUIRE(OkKeys::fromName("Left Arrow") == OK_KEY_LEFT);
    REQUIRE(OkKeys::fromName("Right Control") == OK_KEY_RIGHT_CONTROL);
  }
  SECTION("Every key is found by its own name") {
    for (int k = 0; k < OK_KEY_COUNT; k++) {
      OkKey key = static_cast<OkKey>(k);
      REQUIRE(OkKeys::fromName(OkKeys::getKeyName(key)) == key);
    }
  }
  REQUIRE(OkKeys::fromName("") == OK_KEY_UNKNOWN);
  REQUIRE(OkKeys::fromName("hyper") == OK_KEY_UNKNOWN);
}
