#include "data_handler.h"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <filesystem>

namespace flir {

// Helper function to convert TimestampSource enum to string
std::string timestampSourceToString(TimestampSource source) {
  switch (source) {
    case TimestampSource::HARDWARE:
      return "HARDWARE";
    case TimestampSource::SYSTEM:
      return "SYSTEM";
    case TimestampSource::MONOTONIC_ADJUSTED:
      return "MONOTONIC_ADJUSTED";
    default:
      return "UNKNOWN";
  }
}

std::string ptzSourceToString(PTZSource source) {
  switch (source) {
    case PTZSource::HARDWARE:
      return "HARDWARE";
    case PTZSource::ESTIMATED:
      return "ESTIMATED";
    default:
      return "UNKNOWN";
  }
}

std::string format_metadata_json_object(const FrameMetadata& entry) {
  std::ostringstream oss;
  oss << "    {\n"
      << "      \"frame_id\": " << entry.frame_id << ",\n"
      << "      \"timestamp_ms\": " << entry.timestamp_ms << ",\n"
      << "      \"timestamp_source\": \"" << timestampSourceToString(entry.timestamp_source) << "\",\n"
      << "      \"ptz_source\": \"" << ptzSourceToString(entry.ptz_source) << "\",\n"
      << "      \"camera_type\": \"" << entry.camera_type << "\",\n"
      << "      \"exposure_us\": " << std::fixed << std::setprecision(2) << entry.exposure_us << ",\n"
      << "      \"zoom\": " << entry.zoom << ",\n"
      << "      \"pan\": " << entry.pan << ",\n"
      << "      \"tilt\": " << entry.tilt << ",\n"
      << "      \"latency_ms\": " << entry.latency_ms << "\n"
      << "    }";
  return oss.str();
}

constexpr const char* kJsonFooter = "  ]\n}\n";

MetadataStore::MetadataStore(const std::string& output_dir)
    : output_dir_(output_dir) {
  // Ensure output directory exists
  try {
    std::cerr << "[MetadataStore] Creating metadata directory: " << output_dir << std::endl;
    std::filesystem::create_directories(output_dir);
    std::cerr << "[MetadataStore] Metadata directory created successfully" << std::endl;
  } catch (const std::exception& e) {
    std::cerr << "[MetadataStore] Exception creating directory: " << e.what() << std::endl;
  } catch (...) {
    std::cerr << "[MetadataStore] Unknown error creating directory" << std::endl;
  }

  if (!initialize_files()) {
    std::cerr << "[MetadataStore] Failed to initialize metadata files" << std::endl;
  }
}

MetadataStore::~MetadataStore() {
  save_to_disk();
}

bool MetadataStore::initialize_files() {
  const std::string csv_path = output_dir_ + "/metadata.csv";
  csv_file_.open(csv_path, std::ios::out | std::ios::trunc);
  if (!csv_file_.is_open()) {
    std::cerr << "[MetadataStore] ERROR: Failed to open CSV file for writing: " << csv_path << std::endl;
    return false;
  }
  csv_file_ << "frame_id,timestamp_ms,timestamp_source,ptz_source,camera_type,exposure_us,zoom,pan,tilt,latency_ms\n";
  csv_file_.flush();

  const std::string json_path = output_dir_ + "/metadata.json";
  json_file_.open(json_path, std::ios::in | std::ios::out | std::ios::trunc);
  if (!json_file_.is_open()) {
    std::cerr << "[MetadataStore] ERROR: Failed to open JSON file for writing: " << json_path << std::endl;
    csv_file_.close();
    return false;
  }
  json_file_ << "{\n  \"frames\": [\n" << kJsonFooter;
  json_file_.flush();
  return true;
}

void MetadataStore::write_csv_entry(const FrameMetadata& entry) {
  if (!csv_file_.is_open()) {
    return;
  }

  csv_file_ << entry.frame_id << ","
            << entry.timestamp_ms << ","
            << timestampSourceToString(entry.timestamp_source) << ","
            << ptzSourceToString(entry.ptz_source) << ","
            << entry.camera_type << ","
            << std::fixed << std::setprecision(2)
            << entry.exposure_us << ","
            << entry.zoom << ","
            << entry.pan << ","
            << entry.tilt << ","
            << entry.latency_ms << "\n";
  csv_file_.flush();
}

void MetadataStore::write_json_entry(const FrameMetadata& entry) {
  if (!json_file_.is_open()) {
    return;
  }

  json_file_.seekp(-static_cast<std::streamoff>(std::char_traits<char>::length(kJsonFooter)),
                   std::ios::end);
  if (json_has_entries_) {
    json_file_ << ",\n";
  }
  json_file_ << format_metadata_json_object(entry) << "\n" << kJsonFooter;
  json_file_.flush();
  json_has_entries_ = true;
}

void MetadataStore::add_entry(const FrameMetadata& metadata) {
  std::lock_guard<std::mutex> lock(metadata_mutex_);
  metadata_entries_.push_back(metadata);
  write_csv_entry(metadata);
  write_json_entry(metadata);
}

void MetadataStore::save_to_disk() {
  std::lock_guard<std::mutex> lock(metadata_mutex_);
  std::cerr << "[MetadataStore] Finalizing " << metadata_entries_.size() << " metadata entries" << std::endl;

  if (csv_file_.is_open()) {
    csv_file_.flush();
    csv_file_.close();
  }

  if (json_file_.is_open()) {
    json_file_.flush();
    json_file_.close();
  }
}

}  // namespace flir
