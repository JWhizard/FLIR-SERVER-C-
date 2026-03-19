#pragma once

#include <string>
#include <vector>
#include <memory>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <cstdint>
#include <opencv2/opencv.hpp>
#include "../utils/logger.h"
#include "../utils/timestamp.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

namespace flir {

enum class PTZSource {
  HARDWARE,
  ESTIMATED
};

struct PTZStateSnapshot {
  float pan_degrees;
  float tilt_degrees;
  float zoom_magnification;
  PTZSource source;
};

/**
 * @struct CameraFrame
 * Represents a single frame from the camera with timestamps and metadata
 */
struct CameraFrame {
  cv::Mat data;                    // Frame data (BGR format)
  uint64_t hardware_timestamp_ms;  // Camera hardware timestamp in milliseconds
  uint64_t hardware_timestamp_ns;  // Camera hardware timestamp in nanoseconds (raw)
  uint64_t capture_time_ms;        // System time when frame was captured (milliseconds)
  uint32_t frame_id;               // Sequential frame ID
  float exposure_us;               // Exposure time in microseconds
  float zoom_magnification;        // Optical zoom level (1.0x to 32.0x)
  float pan_degrees;               // Pan position in degrees (0-360)
  float tilt_degrees;              // Tilt position in degrees (-90 to 109)
  PTZSource ptz_source;            // Source of PTZ state attached to the frame
  std::string camera_type;         // "RGB" or "THERMAL"
  double latency_ms;               // Round-trip latency from camera
};

/**
 * @class RTSPStream
 * Handles RTSP stream capture from FLIR camera using FFmpeg
 */
class RTSPStream {
 public:
  RTSPStream(const std::string& rtsp_url, const std::string& camera_type);
  ~RTSPStream();

  bool connect();
  bool disconnect();
  bool is_connected() const { return connected_; }

  /**
   * @brief Get next frame from stream
   * @param frame Output frame structure
   * @return true if frame was successfully retrieved
   */
  bool get_frame(CameraFrame& frame);

  /**
   * @brief Get current FPS of the stream
   */
  double get_fps() const;

  /**
   * @brief Get stream resolution
   */
  cv::Size get_resolution() const;

 private:
  std::string rtsp_url_;
  std::string camera_type_;  // "RGB" or "THERMAL"
  std::atomic<bool> connected_;
  uint32_t frame_counter_;
  TimestampExtractor timestamp_extractor_;

  // FFmpeg contexts
  AVFormatContext* format_ctx_;
  AVCodecContext* codec_ctx_;
  AVFrame* av_frame_;
  AVPacket* av_packet_;
  SwsContext* sws_ctx_;
  int video_stream_index_;
  uint64_t current_timestamp_ns_; // Stores timestamp from the most recent SEI NAL unit

  /**
   * @brief Extract hardware timestamp from H.264 stream
   */
  uint64_t extract_hardware_timestamp(const cv::Mat& frame_data);
};

/**
 * @class CameraDriver
 * Main camera driver class handling both FLIR streams and PTZ control
 */
class CameraDriver {
 public:
  /**
   * @brief Constructor
   * @param camera_ip IP address of the FLIR camera (e.g., "169.254.52.101")
   * @param username Camera username
   * @param password Camera password
   */
  CameraDriver(const std::string& camera_ip = "169.254.52.101",
               const std::string& username = "admin",
               const std::string& password = "Asdfgh918273");
  ~CameraDriver();

  /**
   * @brief Initialize and connect to camera
   * @return true if connection successful
   */
  bool initialize();

  /**
   * @brief Shutdown and disconnect from camera
   */
  void shutdown();

  // ============== PTZ CONTROL ==============

  /**
   * @brief Set pan and tilt position
   * @param pan_degrees Pan in degrees (0-360)
   * @param tilt_degrees Tilt in degrees (-90 to 109)
   * @return true if successful
   */
  bool set_pan_tilt(float pan_degrees, float tilt_degrees);

  /**
   * @brief Move pan and tilt relative to current target position
   * @param pan_delta Change in pan degrees
   * @param tilt_delta Change in tilt degrees
   * @return true if successful
   */
  bool move_pan_tilt(float pan_delta, float tilt_delta);

  /**
   * @brief Get current pan and tilt position
   * @param pan_degrees Output pan in degrees
   * @param tilt_degrees Output tilt in degrees
   * @return true if successful
   */
  bool get_pan_tilt(float& pan_degrees, float& tilt_degrees);

  /**
   * @brief Set zoom for thermal stream
   * @param magnification Zoom level (1.0x to 32.0x)
   * @return true if successful
   */
  bool set_thermal_zoom(float magnification);

  /**
   * @brief Change zoom relative to current target
   * @param zoom_delta Change in magnification
   * @return true if successful
   */
  bool move_thermal_zoom(float zoom_delta);

  /**
   * @brief Get current thermal zoom level
   * @return zoom magnification or -1 on error
   */
  float get_thermal_zoom();

  /**
   * @brief Set zoom for visual stream
   * @param magnification Zoom level (1.0x to 32.0x)
   * @return true if successful
   */
  bool set_visual_zoom(float magnification);

  /**
   * @brief Change zoom relative to current target
   * @param zoom_delta Change in magnification
   * @return true if successful
   */
  bool move_visual_zoom(float zoom_delta);

  /**
   * @brief Get current visual zoom level
   * @return zoom magnification or -1 on error
   */
  float get_visual_zoom();

  /**
   * @brief Get the latest PTZ snapshot
   * @param for_visual_stream Whether the caller is describing the visible stream
   */
  PTZStateSnapshot get_ptz_snapshot(bool for_visual_stream = true);

  /**
   * @brief Enable/disable gyro stabilization (vertical)
   * @param enable true to enable
   * @return true if successful
   */
  bool set_gyro_stabilization(bool enable);

  /**
   * @brief Enable/disable azimuth gyro stabilization (horizontal)
   * @param enable true to enable
   * @return true if successful
   */
  bool set_azimuth_stabilization(bool enable);

  // ============== CAMERA INFO ==============

  /**
   * @brief Get basic camera information
   * @return JSON string with camera model, firmware, etc.
   */
  std::string get_camera_info();

  /**
   * @brief Get current camera temperature
   * @return temperature in Celsius or -999 on error
   */
  float get_temperature();

  /**
   * @brief Measure end-to-end latency from camera to system
   * @return latency in milliseconds
   */
  double measure_latency();

  /**
   * @brief Get latency between thermal and RGB streams
   * @return latency difference in milliseconds
   */
  double get_sync_latency();

  // ============== FRAME CAPTURE ==============

  /**
   * @brief Start capturing frames (spawns capture threads)
   * @return true if successful
   */
  bool start_capture();

  /**
   * @brief Stop capturing frames
   */
  void stop_capture();

  /**
   * @brief Check if currently capturing
   */
  bool is_capturing() const { return capturing_; }

  /**
   * @brief Get next RGB frame (blocking)
   * @param timeout_ms Timeout in milliseconds (-1 for infinite)
   * @return frame or empty frame on timeout
   */
  CameraFrame get_rgb_frame(int timeout_ms = -1);

  /**
   * @brief Get next thermal frame (blocking)
   * @param timeout_ms Timeout in milliseconds (-1 for infinite)
   * @return frame or empty frame on timeout
   */
  CameraFrame get_thermal_frame(int timeout_ms = -1);

  /**
   * @brief Get RGB frame without blocking (returns immediately)
   * @return frame or empty frame if queue empty
   */
  CameraFrame try_get_rgb_frame();

  /**
   * @brief Get thermal frame without blocking (returns immediately)
   * @return frame or empty frame if queue empty
   */
  CameraFrame try_get_thermal_frame();

  /**
   * @brief Get latest RGB frame without consuming queue
   */
  CameraFrame get_latest_rgb_frame();

  /**
   * @brief Get latest thermal frame without consuming queue
   */
  CameraFrame get_latest_thermal_frame();

  /**
   * @brief Get queue sizes for debugging
   */
  size_t get_rgb_queue_size() const;
  size_t get_thermal_queue_size() const;

  /**
   * @brief Set frame queue buffer size
   * @param size Number of frames to buffer (default: 3)
   */
  void set_queue_buffer_size(size_t size) { queue_buffer_size_ = size; }

 private:
  // Camera connection details
  std::string camera_ip_;
  std::string username_;
  std::string password_;

  // RTSP streams
  std::unique_ptr<RTSPStream> rgb_stream_;
  std::unique_ptr<RTSPStream> thermal_stream_;

  // Capture threads
  std::thread rgb_capture_thread_;
  std::thread thermal_capture_thread_;
  std::atomic<bool> capturing_;
  std::atomic<bool> shutdown_requested_;

  // Latest frames for web preview
  std::mutex latest_rgb_mutex_;
  std::mutex latest_thermal_mutex_;
  CameraFrame latest_rgb_frame_;
  CameraFrame latest_thermal_frame_;

  // Frame queues with synchronization
  std::queue<CameraFrame> rgb_frame_queue_;
  std::queue<CameraFrame> thermal_frame_queue_;
  mutable std::mutex rgb_queue_mutex_;
  mutable std::mutex thermal_queue_mutex_;
  std::condition_variable rgb_queue_cv_;
  std::condition_variable thermal_queue_cv_;
  size_t queue_buffer_size_;

  // Logger
  std::shared_ptr<Logger> logger_;

  // PTZ Controller
  class PTZController {
   public:
    PTZController(const std::string& camera_ip, const std::string& username,
                  const std::string& password);
    ~PTZController(); // Added destructor for thread cleanup

    bool set_pan_tilt(float pan, float tilt);
    bool move_pan_tilt(float pan_delta, float tilt_delta);
    bool get_pan_tilt(float& pan, float& tilt);
    bool set_thermal_zoom(float mag);
    bool move_thermal_zoom(float zoom_delta);
    float get_thermal_zoom();
    bool set_visual_zoom(float mag);
    bool move_visual_zoom(float zoom_delta);
    float get_visual_zoom();
    PTZStateSnapshot get_ptz_snapshot(bool for_visual_stream) const;
    bool set_gyro_stabilization(bool enable);
    bool set_azimuth_stabilization(bool enable);
    std::string get_camera_info();
    float get_temperature();
    double measure_latency();

   private:
    std::string camera_ip_;
    std::string username_;
    std::string password_;
    
    // Session management
    std::string session_id_;
    std::chrono::steady_clock::time_point session_time_;
    std::mutex session_mutex_;

    // Threading & Queue
    std::thread worker_thread_;
    std::thread poll_thread_;
    std::atomic<bool> running_;
    std::queue<std::function<void()>> command_queue_;
    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;

    // Cached State (Hardware state)
    std::atomic<float> cached_pan_{0.0f};
    std::atomic<float> cached_tilt_{0.0f};
    std::atomic<float> cached_visual_zoom_{1.0f};
    std::atomic<int64_t> last_hardware_update_ms_{0};
    std::atomic<int64_t> last_estimated_update_ms_{0};

    // Target State (Logical state for relative moves)
    std::atomic<float> target_pan_{0.0f};
    std::atomic<float> target_tilt_{0.0f};
    std::atomic<float> target_zoom_{1.0f};
    std::atomic<bool> target_pan_tilt_initialized_{false};
    std::atomic<bool> target_zoom_initialized_{false};
    
    // Internal methods
    void worker_loop();
    void poll_loop();
    void update_status_cache();
    bool get_session();
    std::string execute_nexus_api(const std::string& command);
    void ensure_pan_tilt_target_initialized();
    void ensure_zoom_target_initialized();
  };

  std::unique_ptr<PTZController> ptz_controller_;

  // Helper methods
  void rgb_capture_loop();
  void thermal_capture_loop();
  CameraFrame get_frame_from_queue(
      std::queue<CameraFrame>& queue,
      std::mutex& queue_mutex,
      std::condition_variable& cv,
      int timeout_ms);
  CameraFrame try_get_frame_from_queue(
      std::queue<CameraFrame>& queue,
      std::mutex& queue_mutex);
};

}  // namespace flir
