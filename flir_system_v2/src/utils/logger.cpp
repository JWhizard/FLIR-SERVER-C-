#include "logger.h"
#include <iomanip>

namespace flir {

Logger::Logger(const std::string& name, const std::string& log_file)
    : name_(name),
      min_level_(LogLevel::DEBUG),
      console_output_(true),
      file_output_(!log_file.empty()) {
  if (!log_file.empty()) {
    log_file_.open(log_file, std::ios::app);
  }
}

Logger::~Logger() {
  if (log_file_.is_open()) {
    log_file_.close();
  }
}

void Logger::debug(const std::string& message) {
  log(LogLevel::DEBUG, message);
}

void Logger::info(const std::string& message) {
  log(LogLevel::INFO, message);
}

void Logger::warning(const std::string& message) {
  log(LogLevel::WARNING, message);
}

void Logger::error(const std::string& message) {
  log(LogLevel::ERROR, message);
}

void Logger::critical(const std::string& message) {
  log(LogLevel::CRITICAL, message);
}

void Logger::log(LogLevel level, const std::string& message) {
  if (level < min_level_) {
    return;
  }

  std::lock_guard<std::mutex> lock(log_mutex_);

  std::string timestamp = get_timestamp();
  std::string level_str = level_to_string(level);
  std::string full_message = "[" + timestamp + "] [" + name_ + "] [" + level_str +
                             "] " + message;

  if (console_output_) {
    std::cout << full_message << std::endl;
  }

  if (file_output_ && log_file_.is_open()) {
    log_file_ << full_message << std::endl;
    log_file_.flush();
  }
}

std::string Logger::level_to_string(LogLevel level) const {
  switch (level) {
    case LogLevel::DEBUG:
      return "DEBUG";
    case LogLevel::INFO:
      return "INFO";
    case LogLevel::WARNING:
      return "WARN";
    case LogLevel::ERROR:
      return "ERROR";
    case LogLevel::CRITICAL:
      return "CRIT";
    default:
      return "UNKNOWN";
  }
}

std::string Logger::get_timestamp() const {
  auto now = std::chrono::system_clock::now();
  auto time = std::chrono::system_clock::to_time_t(now);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch()) %
      1000;

  std::stringstream ss;
  ss << std::put_time(std::localtime(&time), "%Y-%m-%d %H:%M:%S");
  ss << "." << std::setfill('0') << std::setw(3) << ms.count();
  return ss.str();
}

}  // namespace flir
