#include "camera_driver.h"
#include <iostream>

namespace flir {

CameraDriver::CameraDriver(const std::string& camera_ip,
                          const std::string& username,
                          const std::string& password)
    : camera_ip_(camera_ip),
      username_(username),
      password_(password),
      capturing_(false),
      shutdown_requested_(false),
      queue_buffer_size_(3),
      logger_(std::make_shared<Logger>("CameraDriver")) {
  ptz_controller_ = std::make_unique<PTZController>(camera_ip, username, password);
}

CameraDriver::~CameraDriver() {
  shutdown();
}

bool CameraDriver::initialize() {
  logger_->info("Initializing camera driver...");

  // Create RTSP streams with authentication
  std::string rgb_url = "rtsp://" + username_ + ":" + password_ + "@" + camera_ip_ + ":8554/vis.0";
  std::string thermal_url = "rtsp://" + username_ + ":" + password_ + "@" + camera_ip_ + ":8554/ir.0";

  rgb_stream_ = std::make_unique<RTSPStream>(rgb_url, "RGB");
  thermal_stream_ = std::make_unique<RTSPStream>(thermal_url, "THERMAL");

  // Connect to streams
  if (!rgb_stream_->connect()) {
    logger_->error("Failed to connect to RGB stream: " + rgb_url);
    return false;
  }

  if (!thermal_stream_->connect()) {
    logger_->error("Failed to connect to thermal stream: " + thermal_url);
    rgb_stream_->disconnect();
    return false;
  }

  logger_->info("Camera driver initialized successfully");
  logger_->info("RGB resolution: " + std::to_string(rgb_stream_->get_resolution().width) + "x" +
                std::to_string(rgb_stream_->get_resolution().height));
  logger_->info("Thermal resolution: " + std::to_string(thermal_stream_->get_resolution().width) +
                "x" + std::to_string(thermal_stream_->get_resolution().height));
  logger_->info("RGB FPS: " + std::to_string(rgb_stream_->get_fps()));
  logger_->info("Thermal FPS: " + std::to_string(thermal_stream_->get_fps()));

  return true;
}

void CameraDriver::shutdown() {
  logger_->info("Shutting down camera driver...");

  stop_capture();

  if (rgb_stream_) {
    rgb_stream_->disconnect();
  }

  if (thermal_stream_) {
    thermal_stream_->disconnect();
  }

  logger_->info("Camera driver shut down");
}

bool CameraDriver::set_pan_tilt(float pan_degrees, float tilt_degrees) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->set_pan_tilt(pan_degrees, tilt_degrees);
}

bool CameraDriver::move_pan_tilt(float pan_delta, float tilt_delta) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->move_pan_tilt(pan_delta, tilt_delta);
}

bool CameraDriver::get_pan_tilt(float& pan_degrees, float& tilt_degrees) {
  if (!ptz_controller_) {
    return false;
  }
  PTZStateSnapshot snapshot = ptz_controller_->get_ptz_snapshot(true);
  pan_degrees = snapshot.pan_degrees;
  tilt_degrees = snapshot.tilt_degrees;
  return true;
}

bool CameraDriver::set_thermal_zoom(float magnification) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->set_thermal_zoom(magnification);
}

bool CameraDriver::move_thermal_zoom(float zoom_delta) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->move_thermal_zoom(zoom_delta);
}

float CameraDriver::get_thermal_zoom() {
  if (!ptz_controller_) {
    return -1.0f;
  }
  return ptz_controller_->get_ptz_snapshot(false).zoom_magnification;
}

bool CameraDriver::set_visual_zoom(float magnification) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->set_visual_zoom(magnification);
}

bool CameraDriver::move_visual_zoom(float zoom_delta) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->move_visual_zoom(zoom_delta);
}

float CameraDriver::get_visual_zoom() {
  if (!ptz_controller_) {
    return -1.0f;
  }
  return ptz_controller_->get_ptz_snapshot(true).zoom_magnification;
}

PTZStateSnapshot CameraDriver::get_ptz_snapshot(bool for_visual_stream) {
  if (!ptz_controller_) {
    return PTZStateSnapshot{0.0f, 0.0f, 1.0f, PTZSource::ESTIMATED};
  }
  return ptz_controller_->get_ptz_snapshot(for_visual_stream);
}

bool CameraDriver::set_gyro_stabilization(bool enable) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->set_gyro_stabilization(enable);
}

bool CameraDriver::set_azimuth_stabilization(bool enable) {
  if (!ptz_controller_) {
    return false;
  }
  return ptz_controller_->set_azimuth_stabilization(enable);
}

std::string CameraDriver::get_camera_info() {
  if (!ptz_controller_) {
    return "";
  }
  return ptz_controller_->get_camera_info();
}

float CameraDriver::get_temperature() {
  if (!ptz_controller_) {
    return -999.0f;
  }
  return ptz_controller_->get_temperature();
}

double CameraDriver::measure_latency() {
  if (!ptz_controller_) {
    return -1.0;
  }
  return ptz_controller_->measure_latency();
}

double CameraDriver::get_sync_latency() {
  // Measure latency between thermal and RGB streams
  // This is a simplified version - in production you'd want more sophisticated sync
  auto start = std::chrono::high_resolution_clock::now();

  CameraFrame rgb_frame = try_get_rgb_frame();
  CameraFrame thermal_frame = try_get_thermal_frame();

  auto end = std::chrono::high_resolution_clock::now();

  if (!rgb_frame.data.empty() && !thermal_frame.data.empty()) {
    int64_t time_diff =
        static_cast<int64_t>(thermal_frame.capture_time_ms) -
        static_cast<int64_t>(rgb_frame.capture_time_ms);
    return static_cast<double>(time_diff);  // Already in ms
  }

  return 0.0;
}

bool CameraDriver::start_capture() {
  if (capturing_) {
    logger_->warning("Capture already running");
    return false;
  }

  logger_->info("Starting frame capture");

  shutdown_requested_ = false;
  capturing_ = true;

  // Start capture threads
  rgb_capture_thread_ = std::thread(&CameraDriver::rgb_capture_loop, this);
  thermal_capture_thread_ = std::thread(&CameraDriver::thermal_capture_loop, this);

  logger_->info("Capture threads started");

  return true;
}

void CameraDriver::stop_capture() {
  if (!capturing_) {
    return;
  }

  logger_->info("Stopping frame capture");

  shutdown_requested_ = true;
  capturing_ = false;

  // Wait for threads to finish
  if (rgb_capture_thread_.joinable()) {
    rgb_capture_thread_.join();
  }

  if (thermal_capture_thread_.joinable()) {
    thermal_capture_thread_.join();
  }

  logger_->info("Capture stopped");
}

CameraFrame CameraDriver::get_rgb_frame(int timeout_ms) {
  return get_frame_from_queue(rgb_frame_queue_, rgb_queue_mutex_, rgb_queue_cv_, timeout_ms);
}

CameraFrame CameraDriver::get_thermal_frame(int timeout_ms) {
  return get_frame_from_queue(thermal_frame_queue_, thermal_queue_mutex_, thermal_queue_cv_,
                              timeout_ms);
}

CameraFrame CameraDriver::try_get_rgb_frame() {
  return try_get_frame_from_queue(rgb_frame_queue_, rgb_queue_mutex_);
}

CameraFrame CameraDriver::try_get_thermal_frame() {
  return try_get_frame_from_queue(thermal_frame_queue_, thermal_queue_mutex_);
}

CameraFrame CameraDriver::get_latest_rgb_frame() {
  std::lock_guard<std::mutex> lock(latest_rgb_mutex_);
  return latest_rgb_frame_;
}

CameraFrame CameraDriver::get_latest_thermal_frame() {
  std::lock_guard<std::mutex> lock(latest_thermal_mutex_);
  return latest_thermal_frame_;
}

size_t CameraDriver::get_rgb_queue_size() const {
  std::lock_guard<std::mutex> lock(rgb_queue_mutex_);
  return rgb_frame_queue_.size();
}

size_t CameraDriver::get_thermal_queue_size() const {
  std::lock_guard<std::mutex> lock(thermal_queue_mutex_);
  return thermal_frame_queue_.size();
}

void CameraDriver::rgb_capture_loop() {
  logger_->info("RGB capture thread started");

  while (!shutdown_requested_) {
    CameraFrame frame;
    if (!rgb_stream_->get_frame(frame)) {
      continue;
    }

    const PTZStateSnapshot snapshot = get_ptz_snapshot(true);
    frame.pan_degrees = snapshot.pan_degrees;
    frame.tilt_degrees = snapshot.tilt_degrees;
    frame.zoom_magnification = snapshot.zoom_magnification;
    frame.ptz_source = snapshot.source;

    {
      std::lock_guard<std::mutex> lock(rgb_queue_mutex_);

      // Keep buffer size limited
      while (rgb_frame_queue_.size() >= queue_buffer_size_) {
        rgb_frame_queue_.pop();
      }

      rgb_frame_queue_.push(frame);
    }

    {
      std::lock_guard<std::mutex> latest_lock(latest_rgb_mutex_);
      latest_rgb_frame_ = frame;
    }

    rgb_queue_cv_.notify_one();
  }

  logger_->info("RGB capture thread stopped");
}

void CameraDriver::thermal_capture_loop() {
  logger_->info("Thermal capture thread started");

  while (!shutdown_requested_) {
    CameraFrame frame;
    if (!thermal_stream_->get_frame(frame)) {
      continue;
    }

    const PTZStateSnapshot snapshot = get_ptz_snapshot(false);
    frame.pan_degrees = snapshot.pan_degrees;
    frame.tilt_degrees = snapshot.tilt_degrees;
    frame.zoom_magnification = snapshot.zoom_magnification;
    frame.ptz_source = snapshot.source;

    {
      std::lock_guard<std::mutex> lock(thermal_queue_mutex_);

      // Keep buffer size limited
      while (thermal_frame_queue_.size() >= queue_buffer_size_) {
        thermal_frame_queue_.pop();
      }

      thermal_frame_queue_.push(frame);
    }

    {
      std::lock_guard<std::mutex> latest_lock(latest_thermal_mutex_);
      latest_thermal_frame_ = frame;
    }

    thermal_queue_cv_.notify_one();
  }

  logger_->info("Thermal capture thread stopped");
}

CameraFrame CameraDriver::get_frame_from_queue(
    std::queue<CameraFrame>& queue,
    std::mutex& queue_mutex,
    std::condition_variable& cv,
    int timeout_ms) {
  std::unique_lock<std::mutex> lock(queue_mutex);

  if (timeout_ms < 0) {
    // Wait indefinitely
    cv.wait(lock, [&queue] { return !queue.empty(); });
  } else {
    // Wait with timeout
    cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                [&queue] { return !queue.empty(); });
  }

  if (queue.empty()) {
    return CameraFrame();  // Return empty frame on timeout
  }

  CameraFrame frame = queue.front();
  queue.pop();
  return frame;
}

CameraFrame CameraDriver::try_get_frame_from_queue(
    std::queue<CameraFrame>& queue,
    std::mutex& queue_mutex) {
  std::lock_guard<std::mutex> lock(queue_mutex);

  if (queue.empty()) {
    return CameraFrame();  // Return empty frame
  }

  CameraFrame frame = queue.front();
  queue.pop();
  return frame;
}

}  // namespace flir
