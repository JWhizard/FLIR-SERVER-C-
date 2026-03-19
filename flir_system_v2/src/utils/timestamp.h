#pragma once

#include <cstdint>
#include <vector>
#include <chrono>
#include <opencv2/opencv.hpp>

namespace flir {

/**
 * @class TimestampExtractor
 * Extracts hardware timestamps from H.264 stream SEI NAL units
 */
class TimestampExtractor {
 public:
  /**
   * @brief Extract timestamp from H.264 raw buffer (NAL units)
   * @param data Pointer to raw H.264 data
   * @param size Size of data
   * @return timestamp in microseconds, 0 if not found
   */
  static uint64_t extract_timestamp_from_h264_buffer(const uint8_t* data, size_t size);

  /**
   * @brief Extract timestamp from H.264 frame data (Vector wrapper)
   * @param frame_data Raw frame bytes from RTSP stream
   * @return timestamp in microseconds, 0 if not found
   */
  static uint64_t extract_timestamp(const std::vector<uint8_t>& frame_data);

  /**
   * @brief Extract timestamp from OpenCV mat buffer
   * @param mat Frame data
   * @return timestamp in microseconds, 0 if not found
   */
  static uint64_t extract_timestamp(const cv::Mat& mat);

  /**
   * @brief Synchronize camera and system clocks
   * @param camera_timestamp_us Hardware timestamp from camera
   * @return offset to apply to system timestamps to align with camera
   */
  static int64_t calculate_clock_offset(uint64_t camera_timestamp_us);

  /**
   * @brief Get current system time in microseconds
   */
  static uint64_t get_system_time_us();

 private:
  // Magic pattern for FLIR timestamps in H.264 SEI
  static constexpr uint8_t SEI_MAGIC_HIGH = 0xFF;
  static constexpr uint8_t SEI_MAGIC_LOW = 0xFE;

  // Synchronization offset between camera and system clocks
  static int64_t clock_offset_us_;
};

}  // namespace flir
