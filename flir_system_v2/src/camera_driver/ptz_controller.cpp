#include "camera_driver.h"
#include <curl/curl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <iostream>
#include <sstream>

namespace flir {

namespace {

constexpr int64_t kPtzPollIntervalMs = 100;
constexpr int64_t kPtzHardwareFreshnessMs = 250;

int64_t steady_clock_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

size_t write_callback(void* contents, size_t size, size_t nmemb, std::string* userp) {
  userp->append(static_cast<char*>(contents), size * nmemb);
  return size * nmemb;
}

std::string parse_json_value(const std::string& json, const std::string& key) {
  const std::string search_key = "\"" + key + "\"";
  size_t pos = json.find(search_key);
  if (pos == std::string::npos) {
    return "";
  }

  pos += search_key.length();
  while (pos < json.length() &&
         (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ':')) {
    pos++;
  }

  if (pos >= json.length()) {
    return "";
  }

  if (json[pos] == '"') {
    pos++;
    const size_t end = json.find('"', pos);
    if (end == std::string::npos) {
      return "";
    }
    return json.substr(pos, end - pos);
  }

  size_t end = pos;
  while (end < json.length() &&
         (std::isalnum(static_cast<unsigned char>(json[end])) || json[end] == '.' ||
          json[end] == '-')) {
    end++;
  }
  return json.substr(pos, end - pos);
}

}  // namespace

CameraDriver::PTZController::PTZController(const std::string& camera_ip,
                                          const std::string& username,
                                          const std::string& password)
    : camera_ip_(camera_ip),
      username_(username),
      password_(password),
      running_(true) {
  worker_thread_ = std::thread(&PTZController::worker_loop, this);
  poll_thread_ = std::thread(&PTZController::poll_loop, this);
}

CameraDriver::PTZController::~PTZController() {
  running_ = false;
  queue_cv_.notify_all();

  if (worker_thread_.joinable()) {
    worker_thread_.join();
  }
  if (poll_thread_.joinable()) {
    poll_thread_.join();
  }
}

void CameraDriver::PTZController::worker_loop() {
  while (running_) {
    std::function<void()> task;

    {
      std::unique_lock<std::mutex> lock(queue_mutex_);
      queue_cv_.wait(lock, [this] { return !command_queue_.empty() || !running_; });

      if (!running_) {
        break;
      }

      task = std::move(command_queue_.front());
      command_queue_.pop();
    }

    task();
  }
}

void CameraDriver::PTZController::poll_loop() {
  while (running_) {
    update_status_cache();
    std::this_thread::sleep_for(std::chrono::milliseconds(kPtzPollIntervalMs));
  }
}

void CameraDriver::PTZController::update_status_cache() {
  if (!get_session()) {
    return;
  }

  bool updated = false;

  std::string response = execute_nexus_api("PTAzimuthElevationGet");
  const std::string pan_str = parse_json_value(response, "Azimuth");
  const std::string tilt_str = parse_json_value(response, "Elevation");

  if (!pan_str.empty() && !tilt_str.empty()) {
    try {
      cached_pan_ = std::stof(pan_str);
      cached_tilt_ = std::stof(tilt_str);
      if (!target_pan_tilt_initialized_) {
        target_pan_ = cached_pan_.load();
        target_tilt_ = cached_tilt_.load();
        target_pan_tilt_initialized_ = true;
      }
      updated = true;
    } catch (...) {
    }
  }

  response = execute_nexus_api("DLTVFOVMagnificationGet");
  const std::string mag_str = parse_json_value(response, "Magnification");
  if (!mag_str.empty()) {
    try {
      cached_visual_zoom_ = std::stof(mag_str);
      if (!target_zoom_initialized_) {
        target_zoom_ = cached_visual_zoom_.load();
        target_zoom_initialized_ = true;
      }
      updated = true;
    } catch (...) {
    }
  }

  if (updated) {
    last_hardware_update_ms_ = steady_clock_ms();
  }
}

bool CameraDriver::PTZController::get_session() {
  {
    std::lock_guard<std::mutex> lock(session_mutex_);
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - session_time_).count();
    if (!session_id_.empty() && elapsed < 300) {
      return true;
    }
  }

  const std::string response = execute_nexus_api("SERVERWhoAmI");
  const std::string id_str = parse_json_value(response, "Id");
  if (id_str.empty()) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(session_mutex_);
    session_id_ = id_str;
    session_time_ = std::chrono::steady_clock::now();
  }

  execute_nexus_api("SERVERRemoteControlRequest&Forced=1");
  return true;
}

std::string CameraDriver::PTZController::execute_nexus_api(const std::string& command) {
  CURL* curl = curl_easy_init();
  if (!curl) {
    return "";
  }

  std::string url = "http://" + camera_ip_ + "/Nexus.cgi?action=" + command;
  std::string session_id;
  {
    std::lock_guard<std::mutex> lock(session_mutex_);
    session_id = session_id_;
  }

  if (command.find("SERVERWhoAmI") == std::string::npos && !session_id.empty()) {
    url += "&session=" + session_id;
    url += "&tokenoverride=1&_=0";
  }

  const std::string auth = username_ + ":" + password_;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
  curl_easy_setopt(curl, CURLOPT_USERPWD, auth.c_str());
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);

  std::string response;
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);

  const CURLcode res = curl_easy_perform(curl);
  curl_easy_cleanup(curl);

  if (res != CURLE_OK) {
    return "";
  }

  return response;
}

void CameraDriver::PTZController::ensure_pan_tilt_target_initialized() {
  if (!target_pan_tilt_initialized_) {
    target_pan_ = cached_pan_.load();
    target_tilt_ = cached_tilt_.load();
    target_pan_tilt_initialized_ = true;
  }
}

void CameraDriver::PTZController::ensure_zoom_target_initialized() {
  if (!target_zoom_initialized_) {
    target_zoom_ = cached_visual_zoom_.load();
    target_zoom_initialized_ = true;
  }
}

bool CameraDriver::PTZController::set_pan_tilt(float pan, float tilt) {
  if (!get_session()) {
    return false;
  }

  pan = std::clamp(pan, 0.0f, 360.0f);
  tilt = std::clamp(tilt, -90.0f, 109.0f);

  target_pan_ = pan;
  target_tilt_ = tilt;
  target_pan_tilt_initialized_ = true;
  last_estimated_update_ms_ = steady_clock_ms();

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, pan, tilt]() {
      std::ostringstream oss;
      oss << "PTAzimuthElevationSet&Azimuth=" << pan << "&Elevation=" << tilt;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

bool CameraDriver::PTZController::move_pan_tilt(float pan_delta, float tilt_delta) {
  if (!get_session()) {
    return false;
  }

  ensure_pan_tilt_target_initialized();

  float current_pan = target_pan_;
  float current_tilt = target_tilt_;

  float new_pan = current_pan + pan_delta;
  float new_tilt = current_tilt + tilt_delta;

  new_pan = std::fmod(new_pan, 360.0f);
  if (new_pan < 0) {
    new_pan += 360.0f;
  }
  new_tilt = std::clamp(new_tilt, -90.0f, 109.0f);

  target_pan_ = new_pan;
  target_tilt_ = new_tilt;
  last_estimated_update_ms_ = steady_clock_ms();

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, new_pan, new_tilt]() {
      std::ostringstream oss;
      oss << "PTAzimuthElevationSet&Azimuth=" << new_pan << "&Elevation=" << new_tilt;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

bool CameraDriver::PTZController::get_pan_tilt(float& pan, float& tilt) {
  const PTZStateSnapshot snapshot = get_ptz_snapshot(true);
  pan = snapshot.pan_degrees;
  tilt = snapshot.tilt_degrees;
  return true;
}

bool CameraDriver::PTZController::set_thermal_zoom(float mag) {
  if (!get_session()) {
    return false;
  }

  mag = std::clamp(mag, 1.0f, 32.0f);
  target_zoom_ = mag;
  target_zoom_initialized_ = true;
  last_estimated_update_ms_ = steady_clock_ms();

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, mag]() {
      std::ostringstream oss;
      oss << "DLTVFOVMagnificationSet&Magnification=" << mag;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

bool CameraDriver::PTZController::move_thermal_zoom(float zoom_delta) {
  if (!get_session()) {
    return false;
  }

  ensure_zoom_target_initialized();

  const float current_zoom = target_zoom_;
  const float new_zoom = std::clamp(current_zoom + zoom_delta, 1.0f, 32.0f);

  target_zoom_ = new_zoom;
  last_estimated_update_ms_ = steady_clock_ms();

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, new_zoom]() {
      std::ostringstream oss;
      oss << "DLTVFOVMagnificationSet&Magnification=" << new_zoom;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

float CameraDriver::PTZController::get_thermal_zoom() {
  return get_ptz_snapshot(false).zoom_magnification;
}

bool CameraDriver::PTZController::set_visual_zoom(float mag) {
  return set_thermal_zoom(mag);
}

bool CameraDriver::PTZController::move_visual_zoom(float zoom_delta) {
  return move_thermal_zoom(zoom_delta);
}

float CameraDriver::PTZController::get_visual_zoom() {
  return get_ptz_snapshot(true).zoom_magnification;
}

PTZStateSnapshot CameraDriver::PTZController::get_ptz_snapshot(bool for_visual_stream) const {
  (void)for_visual_stream;

  const int64_t now_ms = steady_clock_ms();
  const int64_t last_hardware_ms = last_hardware_update_ms_.load();
  const int64_t last_estimated_ms = last_estimated_update_ms_.load();
  const bool hardware_fresh =
      last_hardware_ms > 0 &&
      (now_ms - last_hardware_ms) <= kPtzHardwareFreshnessMs &&
      last_hardware_ms >= last_estimated_ms;

  if (!hardware_fresh && (target_pan_tilt_initialized_.load() || target_zoom_initialized_.load())) {
    return PTZStateSnapshot{
        target_pan_tilt_initialized_.load() ? target_pan_.load() : cached_pan_.load(),
        target_pan_tilt_initialized_.load() ? target_tilt_.load() : cached_tilt_.load(),
        target_zoom_initialized_.load() ? target_zoom_.load() : cached_visual_zoom_.load(),
        PTZSource::ESTIMATED};
  }

  return PTZStateSnapshot{
      cached_pan_.load(),
      cached_tilt_.load(),
      cached_visual_zoom_.load(),
      PTZSource::HARDWARE};
}

bool CameraDriver::PTZController::set_gyro_stabilization(bool enable) {
  if (!get_session()) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, enable]() {
      const std::string status = enable ? "1" : "0";
      std::ostringstream oss;
      oss << "PTGyroStabilizationSet&Status=" << status;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

bool CameraDriver::PTZController::set_azimuth_stabilization(bool enable) {
  if (!get_session()) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    command_queue_.push([this, enable]() {
      const std::string status = enable ? "1" : "0";
      std::ostringstream oss;
      oss << "PTAzimuthGyroStabilizationSet&Status=" << status;
      execute_nexus_api(oss.str());
    });
  }
  queue_cv_.notify_one();
  return true;
}

std::string CameraDriver::PTZController::get_camera_info() {
  return "FLIR M364C (Mock Info)";
}

float CameraDriver::PTZController::get_temperature() {
  return 25.0f;
}

double CameraDriver::PTZController::measure_latency() {
  const auto start = std::chrono::high_resolution_clock::now();

  if (!get_session()) {
    return -1.0;
  }

  execute_nexus_api("PTAzimuthElevationGet");

  const auto end = std::chrono::high_resolution_clock::now();
  const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
  return static_cast<double>(duration.count());
}

}  // namespace flir
