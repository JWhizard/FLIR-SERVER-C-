#pragma once

#include <string>
#include <fstream>
#include <sstream>
#include <mutex>
#include <chrono>
#include <memory>
#include <iostream>

namespace flir {

/**
 * @enum LogLevel
 * Logging verbosity levels
 */
enum class LogLevel {
  DEBUG = 0,
  INFO = 1,
  WARNING = 2,
  ERROR = 3,
  CRITICAL = 4
};

/**
 * @class Logger
 * Thread-safe logger with file and console output
 */
class Logger {
 public:
  /**
   * @brief Create a logger instance
   * @param name Logger name/category
   * @param log_file Optional log file path
   */
  Logger(const std::string& name, const std::string& log_file = "");

  ~Logger();

  /**
   * @brief Log a message at DEBUG level
   */
  void debug(const std::string& message);

  /**
   * @brief Log a message at INFO level
   */
  void info(const std::string& message);

  /**
   * @brief Log a message at WARNING level
   */
  void warning(const std::string& message);

  /**
   * @brief Log a message at ERROR level
   */
  void error(const std::string& message);

  /**
   * @brief Log a message at CRITICAL level
   */
  void critical(const std::string& message);

  /**
   * @brief Log message with custom level
   */
  void log(LogLevel level, const std::string& message);

  /**
   * @brief Set minimum log level to display
   */
  void set_level(LogLevel level) { min_level_ = level; }

  /**
   * @brief Enable/disable console output
   */
  void set_console_output(bool enable) { console_output_ = enable; }

  /**
   * @brief Enable/disable file output
   */
  void set_file_output(bool enable) { file_output_ = enable; }

 private:
  std::string name_;
  LogLevel min_level_;
  std::ofstream log_file_;
  std::mutex log_mutex_;
  bool console_output_;
  bool file_output_;

  std::string level_to_string(LogLevel level) const;
  std::string get_timestamp() const;
};

}  // namespace flir
