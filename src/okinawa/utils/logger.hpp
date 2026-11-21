#ifndef OK_LOGGER_HPP
#define OK_LOGGER_HPP

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class LogLevel : std::uint8_t {
  Info,
  Warning,
  Error
};

// One line the logger printed, kept so a running app can be asked what
// it said (the get_log tool).
struct OkLogEntry {
  double      unixSeconds;
  LogLevel    level;
  std::string type;
  std::string message;
};

class OkLogger {
public:
  // Delete constructor to prevent instantiation
  OkLogger() = delete;

  // Static logging methods with type filtering
  static void info(const std::string &type, const std::string &message);
  static void info(const std::string &message);
  static void warning(const std::string &type, const std::string &message);
  static void warning(const std::string &message);
  static void error(const std::string &type, const std::string &message);
  static void error(const std::string &message);
  static void log(LogLevel level, const std::string &type,
                  const std::string &message);

  // Configuration methods
  static void enableLogType(const std::string &type);
  static void disableLogType(const std::string &type);
  static bool isLogTypeEnabled(const std::string &type);
  static void enableAllLogTypes();
  static void disableAllLogTypes();

  // How many printed lines are kept in memory.
  static const int RECENT_LINES = 1000;
  // The last `count` kept lines at `minLevel` or above, of `type` when it
  // is not empty, oldest first. Safe from any thread.
  static std::vector<OkLogEntry> recent(int count, LogLevel minLevel,
                                        const std::string &type);
  static void                    clearRecent();

private:
  static std::unordered_map<std::string, bool> &logTypeFilters();
  static bool                                   defaultLogTypeEnabled;
};

// Convenience functions for easier use
// clang-format off
// namespace Log {
//   inline void info(const std::string& message) { OkLogger::info(message); }
//   inline void warning(const std::string& message) { OkLogger::warning(message); }
//   inline void error(const std::string& message) { OkLogger::error(message); }
// }
// clang-format on

#endif
