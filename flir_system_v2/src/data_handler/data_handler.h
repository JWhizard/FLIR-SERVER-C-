#pragma once

#include <string>
#include <vector>
#include <memory>
#include <thread>
#include <queue>
#include <mutex>
#include <atomic>
#include <condition_variable>
#include <map>
#include <cstdint>
#include <fstream>
#include <opencv2/opencv.hpp>
#include "../camera_driver/camera_driver.h"
#include "../utils/logger.h"

namespace flir {

/**
 * @enum StorageFormat
 * Supported output formats for frame data
 */
enum class StorageFormat {
  H5,      // HDF5 individual frames
  PNG,     // PNG snapshots
  JPG,     // JPG snapshots
  RAW,     // Raw binary data
};

enum class TimestampSource {
  HARDWARE,            // Timestamp from camera hardware
  SYSTEM,              // Timestamp from system clock (arrival time)
  MONOTONIC_ADJUSTED   // Timestamp was adjusted to ensure monotonicity
};

/**
 * @struct FrameMetadata
 * Metadata associated with a frame
 */
struct FrameMetadata {
  uint64_t timestamp_ms;           // Hardware timestamp (milliseconds)
  uint64_t timestamp_ns;           // Hardware timestamp (nanoseconds)
  TimestampSource timestamp_source; // Source of the timestamp
  PTZSource ptz_source;            // Source of pan/tilt/zoom values
  std::string file_uuid;           // Short per-frame UUID fragment used in filenames
  float exposure_us;               // Exposure in microseconds
  float zoom;                      // Zoom magnification
  float pan;                       // Pan in degrees
  float tilt;                      // Tilt in degrees
  std::string camera_type;         // "RGB" or "THERMAL"
  uint32_t frame_id;               // Sequential frame ID
  double latency_ms;               // Capture latency
};

std::string build_frame_filename_stem(const FrameMetadata& metadata);

/**
 * @class H5Writer
 * Writes frames to HDF5 format
 */
class H5Writer {
 public:
  H5Writer(const std::string& output_path);
  ~H5Writer();

  /**
   * @brief Write a single frame to H5 file
   * @param frame Frame data
   * @param metadata Frame metadata
   * @return true if successful
   */
  bool write_frame(const cv::Mat& frame, const FrameMetadata& metadata);

  /**
   * @brief Flush and close the H5 file
   */
  void close();

  bool is_open() const { return is_open_; }
  uint32_t get_frame_count() const { return frame_count_; }

 private:
  std::string output_path_;
  void* h5_file_;  // hid_t (HDF5 file ID)
  std::mutex write_mutex_;
  uint32_t frame_count_;
  bool is_open_;
};

/**
 * @class PNGWriter
 * Writes frame snapshots as PNG images
 */
class PNGWriter {
 public:
  PNGWriter(const std::string& output_dir);

  /**
   * @brief Write a frame as PNG
   * @param frame Frame data
   * @param metadata Frame metadata
   * @param custom_name Optional custom filename (default: uses timestamp)
   * @return true if successful
   */
  bool write_frame(const cv::Mat& frame,
                   const FrameMetadata& metadata,
                   const std::string& custom_name = "");

 private:
  std::string output_dir_;
};

/**
 * @class JPGWriter
 * Writes frame snapshots as JPG images
 */
class JPGWriter {
 public:
  JPGWriter(const std::string& output_dir);

  /**
   * @brief Write a frame as JPG
   * @param frame Frame data
   * @param metadata Frame metadata
   * @param custom_name Optional custom filename (default: uses timestamp)
   * @return true if successful
   */
  bool write_frame(const cv::Mat& frame,
                   const FrameMetadata& metadata,
                   const std::string& custom_name = "");

 private:
  std::string output_dir_;
};

/**
 * @class RawWriter
 * Writes frame data as raw binary files
 */
class RawWriter {
 public:
  RawWriter(const std::string& output_dir);

  /**
   * @brief Write a frame as raw binary
   * @param frame Frame data
   * @param metadata Frame metadata
   * @return true if successful
   */
  bool write_frame(const cv::Mat& frame, const FrameMetadata& metadata);

 private:
  std::string output_dir_;
};

/**
 * @class MetadataStore
 * Streams metadata for all frames to JSON/CSV during recording
 */
class MetadataStore {
 public:
  MetadataStore(const std::string& output_dir);
  ~MetadataStore();

  /**
   * @brief Add metadata entry for a frame
   * @param metadata Frame metadata
   */
  void add_entry(const FrameMetadata& metadata);

  /**
   * @brief Flush metadata to disk and finalize files
   */
  void save_to_disk();

  uint32_t get_entry_count() const { return metadata_entries_.size(); }

 private:
  std::string output_dir_;
  std::vector<FrameMetadata> metadata_entries_;
  std::mutex metadata_mutex_;
  std::ofstream csv_file_;
  std::fstream json_file_;
  bool json_has_entries_ = false;

  bool initialize_files();
  void write_csv_entry(const FrameMetadata& metadata);
  void write_json_entry(const FrameMetadata& metadata);
};

/**
 * @class DataHandler
 * Main data handler orchestrating frame storage in various formats
 */
class DataHandler {
 public:
  /**
   * @brief Constructor
   * @param session_name Name of the session (used for directory naming)
   * @param base_path Base path for data storage (default: /media/imsel/4TBSSD/Data/)
   */
  DataHandler(const std::string& session_name,
              const std::string& base_path = "/media/imsel/4TBSSD/Data/");
  ~DataHandler();

  /**
   * @brief Initialize data storage (workers only)
   * @param formats Vector of formats to enable
   * @param video_width Width for MP4 output (if MP4 enabled)
   * @param video_height Height for MP4 output (if MP4 enabled)
   * @return true if successful
   */
  bool initialize(const std::vector<StorageFormat>& formats,
                  int video_width = 640,
                  int video_height = 480);

  /**
   * @brief Start recording to a new session folder
   * @return true if started successfully
   */
  bool start_recording();

  /**
   * @brief Stop recording
   */
  void stop_recording();

  /**
   * @brief Check if currently recording
   */
  bool is_recording() const { return is_recording_; }

  /**
   * @brief Shutdown and flush all data
   */
  void shutdown();

  /**
   * @brief Process a frame (write to all enabled formats)
   * @param frame Camera frame with metadata
   * @return true if successful
   */
  bool process_frame(const CameraFrame& frame);

  /**
   * @brief Get storage statistics
   * @return map of format name -> frame count
   */
  std::map<std::string, uint32_t> get_statistics() const;

  /**
   * @brief Get total bytes written
   */
  uint64_t get_bytes_written() const { return bytes_written_; }

  /**
   * @brief Get output directory path
   */
  std::string get_output_dir() const { return output_dir_; }

  /**
   * @brief Set the base path for recording
   * @param path New base path directory
   */
  void set_base_path(const std::string& path);

  /**
   * @brief Get the current base path
   */
  std::string get_base_path() const { return base_path_; }

  /**
   * @brief Check if a format is enabled
   */
  bool is_format_enabled(StorageFormat format) const;

  /**
   * @brief Set the max persisted frame rate per camera stream
   * @param fps Frames per second, or <= 0 for unlimited
   */
  void set_save_fps(double fps);

  /**
   * @brief Set the number of worker threads for each camera stream
   */
  void set_thread_counts(int rgb, int thermal);

 private:
  std::string session_name_;
  std::string base_path_;
  std::string output_dir_;

  // Storage writers
  std::unique_ptr<H5Writer> h5_writer_;
  std::unique_ptr<PNGWriter> png_writer_;
  std::unique_ptr<JPGWriter> jpg_writer_;
  std::unique_ptr<RawWriter> raw_writer_;
  std::unique_ptr<MetadataStore> metadata_store_;

  // Enabled formats
  std::map<StorageFormat, bool> enabled_formats_;

  // Statistics
  std::atomic<uint64_t> bytes_written_;
  std::mutex stats_mutex_;
  std::atomic<uint32_t> png_written_{0};
  std::atomic<uint32_t> jpg_written_{0};
  std::atomic<uint32_t> raw_written_{0};

  // Recording state
  std::atomic<bool> is_recording_{false};
  std::mutex writer_mutex_;
  std::mutex save_rate_mutex_;

  // Logger
  std::shared_ptr<Logger> logger_;

  // Helper methods
  std::string create_output_directory();
  FrameMetadata extract_metadata(const CameraFrame& frame);
  bool should_save_frame(const FrameMetadata& metadata);

      // Worker thread structures
      struct FrameTask {
        cv::Mat data;
        FrameMetadata metadata;
      };
  
      // RGB and THERMAL worker threads
      int rgb_worker_count_ = 4;
      int thermal_worker_count_ = 4;
      
      void rgb_processing_worker();
      void thermal_processing_worker();
  std::queue<FrameTask> rgb_queue_;
  std::queue<FrameTask> thermal_queue_;
  std::mutex rgb_queue_mutex_;
  std::mutex thermal_queue_mutex_;
  std::condition_variable rgb_queue_cv_;
  std::condition_variable thermal_queue_cv_;
  std::vector<std::thread> rgb_worker_threads_;
  std::vector<std::thread> thermal_worker_threads_;
  std::atomic<bool> shutdown_requested_{false};

  double save_fps_{0.0};
  uint64_t min_save_interval_ns_{0};
  std::map<std::string, uint64_t> last_saved_timestamps_ns_;
  std::map<std::string, uint64_t> last_timestamps_ms_;
};

}  // namespace flir
