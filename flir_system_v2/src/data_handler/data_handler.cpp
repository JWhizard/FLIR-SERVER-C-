#include "data_handler.h"
#include <filesystem>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cstdlib>
#include <random>
// #include <opencv2/videoio/registry.hpp> // No longer needed for MP4

namespace flir {

namespace {

uint64_t fps_to_interval_ns(double fps) {
  if (fps <= 0.0) {
    return 0;
  }

  const auto interval = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::duration<double>(1.0 / fps));
  return std::max<uint64_t>(1, static_cast<uint64_t>(interval.count()));
}

std::string generate_short_uuid_fragment() {
  static thread_local std::mt19937 generator(std::random_device{}());
  static thread_local std::uniform_int_distribution<uint32_t> distribution(
      0, std::numeric_limits<uint32_t>::max());

  std::ostringstream oss;
  oss << std::hex << std::nouppercase << std::setfill('0') << std::setw(8)
      << distribution(generator);
  return oss.str();
}

}  // namespace

std::string build_frame_filename_stem(const FrameMetadata& metadata) {
  std::ostringstream oss;
  oss << std::setfill('0') << std::setw(8) << metadata.frame_id
      << "_" << metadata.file_uuid
      << "_ns" << metadata.timestamp_ns;
  return oss.str();
}

DataHandler::DataHandler(const std::string& session_name,
                        const std::string& base_path)
    : session_name_(session_name),
      base_path_(base_path),
      bytes_written_(0),
      logger_(std::make_shared<Logger>("DataHandler")) {}

DataHandler::~DataHandler() {
  shutdown();
}

bool DataHandler::initialize(const std::vector<StorageFormat>& formats,
                            int video_width,
                            int video_height) {
  logger_->info("Initializing data handler with session: " + session_name_);
  logger_->info("Base path: " + base_path_);
  
  // Store requested formats
  logger_->info("Requested formats: " + std::to_string(formats.size()));

  // Initialize enabled formats map
  for (const auto& format : formats) {
    enabled_formats_[format] = true;
  }

  // Start RGB and THERMAL processing worker threads (multiple per stream)
  shutdown_requested_ = false;
  for (int i = 0; i < rgb_worker_count_; ++i) {
    rgb_worker_threads_.emplace_back(&DataHandler::rgb_processing_worker, this);
  }
  for (int i = 0; i < thermal_worker_count_; ++i) {
    thermal_worker_threads_.emplace_back(&DataHandler::thermal_processing_worker, this);
  }
  logger_->info("Frame processing workers started (" + std::to_string(rgb_worker_count_) +
                " RGB + " + std::to_string(thermal_worker_count_) + " THERMAL)");

  return true;
}

bool DataHandler::start_recording() {
  std::lock_guard<std::mutex> lock(writer_mutex_);
  if (is_recording_) {
    logger_->warning("Recording already in progress");
    return true;
  }

  logger_->info("Starting recording...");

  // Create output directory
  output_dir_ = create_output_directory();
  if (output_dir_.empty()) {
    logger_->error("Failed to create output directory");
    return false;
  }

  logger_->info("Output directory: " + output_dir_);

  try {
    // Initialize H5 writer
    const char* disable_h5_env = std::getenv("DISABLE_H5");
    if (disable_h5_env != nullptr && std::string(disable_h5_env) == "1") {
      enabled_formats_[StorageFormat::H5] = false;
      logger_->warning("H5 writing disabled (set DISABLE_H5=1)");
    } else if (enabled_formats_[StorageFormat::H5]) {
      std::string h5_dir = output_dir_ + "/HDF5";
      std::filesystem::create_directories(h5_dir);
      std::string h5_path = h5_dir + "/data.h5";
      h5_writer_ = std::make_unique<H5Writer>(h5_path);
      if (!h5_writer_->is_open()) {
        logger_->warning("Failed to initialize H5 writer");
        h5_writer_ = nullptr;
        enabled_formats_[StorageFormat::H5] = false;
      } else {
        logger_->info("H5 writer initialized");
      }
    }

    // Initialize PNG writer
    const char* disable_png_env = std::getenv("DISABLE_PNG");
    if (disable_png_env != nullptr && std::string(disable_png_env) == "1") {
      enabled_formats_[StorageFormat::PNG] = false;
      logger_->warning("PNG writing disabled (set DISABLE_PNG=1)");
    } else if (enabled_formats_[StorageFormat::PNG]) {
      std::string png_dir = output_dir_ + "/PNG";
      png_writer_ = std::make_unique<PNGWriter>(png_dir);
      logger_->info("PNG writer initialized");
    }

    // Initialize JPG writer
    const char* disable_jpg_env = std::getenv("DISABLE_JPG");
    if (disable_jpg_env != nullptr && std::string(disable_jpg_env) == "1") {
      enabled_formats_[StorageFormat::JPG] = false;
      logger_->warning("JPG writing disabled (set DISABLE_JPG=1)");
    } else if (enabled_formats_[StorageFormat::JPG]) {
      std::string jpg_dir = output_dir_ + "/JPG";
      jpg_writer_ = std::make_unique<JPGWriter>(jpg_dir);
      logger_->info("JPG writer initialized");
    }

    // Initialize RAW writer
    const char* disable_raw_env = std::getenv("DISABLE_RAW");
    if (disable_raw_env != nullptr && std::string(disable_raw_env) == "1") {
      enabled_formats_[StorageFormat::RAW] = false;
      logger_->warning("RAW writing disabled (set DISABLE_RAW=1)");
    } else if (enabled_formats_[StorageFormat::RAW]) {
      std::string raw_dir = output_dir_ + "/RAW";
      raw_writer_ = std::make_unique<RawWriter>(raw_dir);
      logger_->info("RAW writer initialized");
    }

    // Initialize metadata store
    if (!enabled_formats_.empty()) {
      metadata_store_ = std::make_unique<MetadataStore>(output_dir_);
      logger_->info("Metadata store initialized");
    }
    
    // Reset stats
    bytes_written_ = 0;
    png_written_ = 0;
    jpg_written_ = 0;
    raw_written_ = 0;
    {
      std::lock_guard<std::mutex> save_rate_lock(save_rate_mutex_);
      last_saved_timestamps_ns_.clear();
    }
    
    is_recording_ = true;
    return true;

  } catch (const std::exception& e) {
    logger_->error("Exception during recording start: " + std::string(e.what()));
    // Cleanup if failed
    h5_writer_.reset();
    png_writer_.reset();
    jpg_writer_.reset();
    raw_writer_.reset();
    metadata_store_.reset();
    return false;
  }
}

void DataHandler::stop_recording() {
  std::lock_guard<std::mutex> lock(writer_mutex_);
  if (!is_recording_) {
    return;
  }

  logger_->info("Stopping recording...");
  is_recording_ = false;

  // Save metadata
  if (metadata_store_) {
    metadata_store_->save_to_disk();
  }

  // Close writers
  if (h5_writer_) {
    h5_writer_->close();
  }
  
  // Release resources
  h5_writer_.reset();
  png_writer_.reset();
  jpg_writer_.reset();
  raw_writer_.reset();
  metadata_store_.reset();
  {
    std::lock_guard<std::mutex> save_rate_lock(save_rate_mutex_);
    last_saved_timestamps_ns_.clear();
  }

  logger_->info("Recording stopped. Total bytes written: " +
                std::to_string(bytes_written_));
}

void DataHandler::set_thread_counts(int rgb, int thermal) {
  rgb_worker_count_ = std::max(1, rgb);
  thermal_worker_count_ = std::max(1, thermal);
}

void DataHandler::set_save_fps(double fps) {
  std::lock_guard<std::mutex> lock(save_rate_mutex_);
  save_fps_ = fps > 0.0 ? fps : 0.0;
  min_save_interval_ns_ = fps_to_interval_ns(save_fps_);
  last_saved_timestamps_ns_.clear();

  if (save_fps_ > 0.0) {
    logger_->info("Persisted frame rate limited to " + std::to_string(save_fps_) +
                  " FPS per camera stream");
  } else {
    logger_->info("Persisted frame rate limit disabled");
  }
}

void DataHandler::set_base_path(const std::string& path) {
  std::lock_guard<std::mutex> lock(writer_mutex_);
  if (is_recording_) {
    logger_->warning("Cannot change base path while recording");
    return;
  }
  base_path_ = path;
  logger_->info("Base path changed to: " + base_path_);
}

void DataHandler::shutdown() {
  logger_->info("Shutting down data handler");

  // Stop worker threads
  shutdown_requested_ = true;
  rgb_queue_cv_.notify_all();
  thermal_queue_cv_.notify_all();

  for (auto& thread : rgb_worker_threads_) {
    if (thread.joinable()) {
      thread.join();
    }
  }

  for (auto& thread : thermal_worker_threads_) {
    if (thread.joinable()) {
      thread.join();
    }
  }

  // Ensure recording is stopped and writers are closed
  stop_recording();

  logger_->info("Data handler shut down.");
}

bool DataHandler::process_frame(const CameraFrame& frame) {
  if (frame.data.empty()) {
    logger_->error("Frame data is empty");
    return false;
  }

  // Check if recording is enabled
  if (!is_recording_) {
    return true;
  }

  // Check for selective write disabling
  static bool disable_rgb = [](){
      const char* s = std::getenv("DISABLE_RGB_WRITE");
      return s && std::string(s) == "1";
  }();
  static bool disable_thermal = [](){
      const char* s = std::getenv("DISABLE_THERMAL_WRITE");
      return s && std::string(s) == "1";
  }();

  if (frame.camera_type == "RGB" && disable_rgb) return true;
  if (frame.camera_type == "THERMAL" && disable_thermal) return true;

  FrameMetadata metadata = extract_metadata(frame);
  if (!should_save_frame(metadata)) {
    return true;
  }

  // Queue frame to appropriate worker thread
  FrameTask task{frame.data.clone(), metadata};

  if (frame.camera_type == "RGB") {
    {
      std::lock_guard<std::mutex> lock(rgb_queue_mutex_);
      rgb_queue_.push(task);
    }
    rgb_queue_cv_.notify_one();
  } else if (frame.camera_type == "THERMAL") {
    {
      std::lock_guard<std::mutex> lock(thermal_queue_mutex_);
      thermal_queue_.push(task);
    }
    thermal_queue_cv_.notify_one();
  } else {
    logger_->warning("Unknown camera type: " + frame.camera_type);
    return false;
  }

  return true;
}

std::map<std::string, uint32_t> DataHandler::get_statistics() const {
  std::map<std::string, uint32_t> stats;

  if (h5_writer_) {
    stats["H5"] = h5_writer_->get_frame_count();
  }

  if (png_writer_) {
    stats["PNG"] = png_written_.load();
  }

  if (jpg_writer_) {
    stats["JPG"] = jpg_written_.load();
  }

  if (raw_writer_) {
    stats["RAW"] = raw_written_.load();
  }

  if (metadata_store_) {
    stats["METADATA"] = metadata_store_->get_entry_count();
  }

  return stats;
}

bool DataHandler::is_format_enabled(StorageFormat format) const {
  auto it = enabled_formats_.find(format);
  if (it != enabled_formats_.end()) {
    return it->second;
  }
  return false;
}

bool DataHandler::should_save_frame(const FrameMetadata& metadata) {
  std::lock_guard<std::mutex> lock(save_rate_mutex_);
  if (min_save_interval_ns_ == 0) {
    return true;
  }

  uint64_t& last_saved_timestamp_ns = last_saved_timestamps_ns_[metadata.camera_type];
  if (last_saved_timestamp_ns != 0 &&
      metadata.timestamp_ns < last_saved_timestamp_ns + min_save_interval_ns_) {
    return false;
  }

  last_saved_timestamp_ns = metadata.timestamp_ns;
  return true;
}

std::string DataHandler::create_output_directory() {
  try {
    // Ensure base path exists (expected to be SSD mount like /media/imsel/4TBSSD/Data/)
    std::filesystem::path base(base_path_);
    std::error_code ec;
    if (!std::filesystem::exists(base, ec)) {
      if (!std::filesystem::create_directories(base, ec) || ec) {
        logger_->error("Base path '" + base_path_ + "' unavailable: " + ec.message());
        return "";
      }
    }

    // Create directory with timestamp: YYYY-MM-DD_HH-MM-SS
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);

    std::ostringstream oss;
    oss << std::put_time(std::localtime(&time), "%Y-%m-%d_%H-%M-%S");
    std::string timestamp = oss.str();

    std::filesystem::path session_dir = base / (session_name_ + "_" + timestamp);
    if (!std::filesystem::create_directories(session_dir, ec) && ec) {
      logger_->error("Failed to create directory: " + ec.message());
      return "";
    }

    return session_dir.string();
  } catch (const std::exception& e) {
    logger_->error("Failed to create directory: " + std::string(e.what()));
    return "";
  }
}

FrameMetadata DataHandler::extract_metadata(const CameraFrame& frame) {
  FrameMetadata metadata;
  metadata.file_uuid = generate_short_uuid_fragment();
  metadata.exposure_us = frame.exposure_us;
  metadata.zoom = frame.zoom_magnification;
  metadata.pan = frame.pan_degrees;
  metadata.tilt = frame.tilt_degrees;
  metadata.ptz_source = frame.ptz_source;
  metadata.camera_type = frame.camera_type;
  metadata.frame_id = frame.frame_id;
  metadata.latency_ms = frame.latency_ms;

  // Prioritize hardware timestamp
  if (frame.hardware_timestamp_ns > 0) { // Check ns for validity
    metadata.timestamp_ms = frame.hardware_timestamp_ns / 1000000;
    metadata.timestamp_ns = frame.hardware_timestamp_ns;
    metadata.timestamp_source = TimestampSource::HARDWARE;
  } else {
    // Fallback to system capture time (already in ms)
    metadata.timestamp_ms = frame.capture_time_ms;
    metadata.timestamp_ns = frame.capture_time_ms * 1000000;
    metadata.timestamp_source = TimestampSource::SYSTEM;
  }

  // Ensure timestamps are monotonic *per camera type*
  std::lock_guard<std::mutex> lock(stats_mutex_); // Protect access to last_timestamps_ms_
  uint64_t last_ts_for_camera = last_timestamps_ms_[frame.camera_type];

  if (metadata.timestamp_ms <= last_ts_for_camera) {
    metadata.timestamp_ms = last_ts_for_camera + 1;
    metadata.timestamp_ns = metadata.timestamp_ms * 1000000; // Recalculate ns from adjusted ms
    metadata.timestamp_source = TimestampSource::MONOTONIC_ADJUSTED;
  }
  last_timestamps_ms_[frame.camera_type] = metadata.timestamp_ms;

  return metadata;
}

void DataHandler::rgb_processing_worker() {
  logger_->info("RGB processing worker started");

  while (!shutdown_requested_) {
    FrameTask task;
    {
      std::unique_lock<std::mutex> lock(rgb_queue_mutex_);
      rgb_queue_cv_.wait(lock, [this] { return !rgb_queue_.empty() || shutdown_requested_; });

      if (shutdown_requested_ && rgb_queue_.empty()) {
        break;
      }

      if (rgb_queue_.empty()) {
        continue;
      }

      task = rgb_queue_.front();
      rgb_queue_.pop();
    }

    // Process frame
    uint64_t frame_bytes = task.data.total() * task.data.elemSize();

    try {
      std::lock_guard<std::mutex> lock(writer_mutex_);
      if (!is_recording_) continue;

      // Write to enabled formats
      if (enabled_formats_[StorageFormat::H5] && h5_writer_) {
        if (!h5_writer_->write_frame(task.data, task.metadata)) {
          logger_->warning("Failed to write H5 frame " + std::to_string(task.metadata.frame_id));
        } else {
          bytes_written_ += frame_bytes;
        }
      }

      if (enabled_formats_[StorageFormat::PNG] && png_writer_) {
        if (png_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          png_written_++;
        } else {
          logger_->warning("Failed to write PNG snapshot for frame " + std::to_string(task.metadata.frame_id));
        }
      }

      if (enabled_formats_[StorageFormat::JPG] && jpg_writer_) {
        if (jpg_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          jpg_written_++;
        } else {
          logger_->warning("Failed to write JPG snapshot for frame " + std::to_string(task.metadata.frame_id));
        }
      }

      if (enabled_formats_[StorageFormat::RAW] && raw_writer_) {
        if (raw_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          raw_written_++;
        } else {
          logger_->warning("Failed to write RAW frame " + std::to_string(task.metadata.frame_id));
        }
      }

      // Store metadata
      if (metadata_store_) {
        metadata_store_->add_entry(task.metadata);
      }
    } catch (const std::exception& e) {
      logger_->error("Exception in RGB worker processing frame " + std::to_string(task.metadata.frame_id) +
                     ": " + std::string(e.what()));
    }
  }

  logger_->info("RGB processing worker stopped");
}

void DataHandler::thermal_processing_worker() {
  logger_->info("THERMAL processing worker started");

  while (!shutdown_requested_) {
    FrameTask task;
    {
      std::unique_lock<std::mutex> lock(thermal_queue_mutex_);
      thermal_queue_cv_.wait(lock, [this] { return !thermal_queue_.empty() || shutdown_requested_; });

      if (shutdown_requested_ && thermal_queue_.empty()) {
        break;
      }

      if (thermal_queue_.empty()) {
        continue;
      }

      task = thermal_queue_.front();
      thermal_queue_.pop();
    }

    // Process frame
    uint64_t frame_bytes = task.data.total() * task.data.elemSize();

    try {
      std::lock_guard<std::mutex> lock(writer_mutex_);
      if (!is_recording_) continue;

      // Write to enabled formats
      if (enabled_formats_[StorageFormat::H5] && h5_writer_) {
        if (!h5_writer_->write_frame(task.data, task.metadata)) {
          logger_->warning("Failed to write H5 frame " + std::to_string(task.metadata.frame_id));
        } else {
          bytes_written_ += frame_bytes;
        }
      }

      if (enabled_formats_[StorageFormat::PNG] && png_writer_) {
        if (png_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          png_written_++;
        } else {
          logger_->warning("Failed to write PNG snapshot for frame " + std::to_string(task.metadata.frame_id));
        }
      }

      if (enabled_formats_[StorageFormat::JPG] && jpg_writer_) {
        if (jpg_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          jpg_written_++;
        } else {
          logger_->warning("Failed to write JPG snapshot for frame " + std::to_string(task.metadata.frame_id));
        }
      }

      if (enabled_formats_[StorageFormat::RAW] && raw_writer_) {
        if (raw_writer_->write_frame(task.data, task.metadata)) {
          bytes_written_ += frame_bytes;
          raw_written_++;
        } else {
          logger_->warning("Failed to write RAW frame " + std::to_string(task.metadata.frame_id));
        }
      }

      // Store metadata
      if (metadata_store_) {
        metadata_store_->add_entry(task.metadata);
      }
    } catch (const std::exception& e) {
      logger_->error("Exception in THERMAL worker processing frame " + std::to_string(task.metadata.frame_id) +
                     ": " + std::string(e.what()));
    }
  }

  logger_->info("THERMAL processing worker stopped");
}

}  // namespace flir
