// tests/ok-logger-ring-test.cpp
#include "okinawa/utils/logger.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

TEST_CASE("The logger keeps its recent lines", "[logger-ring]") {
  OkLogger::clearRecent();
  OkLogger::info("Ring", "one");
  OkLogger::warning("Ring", "two");
  OkLogger::error("Other", "three");

  std::vector<OkLogEntry> all = OkLogger::recent(10, LogLevel::Info, "");
  REQUIRE(all.size() == 3);
  REQUIRE(all[0].message == "one");  // oldest first
  REQUIRE(all[2].type == "Other");

  std::vector<OkLogEntry> bad = OkLogger::recent(10, LogLevel::Warning, "");
  REQUIRE(bad.size() == 2);

  std::vector<OkLogEntry> ring = OkLogger::recent(10, LogLevel::Info, "Ring");
  REQUIRE(ring.size() == 2);

  std::vector<OkLogEntry> last = OkLogger::recent(1, LogLevel::Info, "");
  REQUIRE(last.size() == 1);
  REQUIRE(last[0].message == "three");

  SECTION("It holds a bounded number of lines") {
    for (int i = 0; i < OkLogger::RECENT_LINES + 10; i++) {
      OkLogger::info("Flood", std::to_string(i));
    }
    std::vector<OkLogEntry> kept =
        OkLogger::recent(OkLogger::RECENT_LINES * 2, LogLevel::Info, "");
    REQUIRE(static_cast<int>(kept.size()) == OkLogger::RECENT_LINES);
  }
  OkLogger::clearRecent();
}
