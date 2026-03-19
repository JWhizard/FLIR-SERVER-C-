#include "data_handler.h"
#include <filesystem>
#include <sstream>
#include <fstream>

namespace flir {

RawWriter::RawWriter(const std::string& output_dir)
    : output_dir_(output_dir) {
  // Ensure output directory and subdirectories exist
  try {
    std::cerr << "[RawWriter] Creating RAW directory: " << output_dir << std::endl;
    std::filesystem::create_directories(output_dir);

    // Create RGB and THERMAL subdirectories
    std::filesystem::path rgb_dir = std::filesystem::path(output_dir) / "RGB";
    std::filesystem::path thermal_dir = std::filesystem::path(output_dir) / "THERMAL";
    std::filesystem::create_directories(rgb_dir);
    std::filesystem::create_directories(thermal_dir);

    std::cerr << "[RawWriter] RAW directory created successfully" << std::endl;
  } catch (const std::exception& e) {
    std::cerr << "[RawWriter] Exception creating directory: " << e.what() << std::endl;
  } catch (...) {
    std::cerr << "[RawWriter] Unknown error creating directory" << std::endl;
  }
}

bool RawWriter::write_frame(const cv::Mat& frame, const FrameMetadata& metadata) {
  if (frame.empty()) {
    std::cerr << "[RawWriter] Frame is empty, cannot write RAW" << std::endl;
    return false;
  }

  const std::string filename = build_frame_filename_stem(metadata) + ".raw";

  // Determine subdirectory based on camera type
  std::string subdir = (metadata.camera_type == "THERMAL") ? "THERMAL" : "RGB";
  std::string filepath = output_dir_ + "/" + subdir + "/" + filename;

  try {
    // Open file for binary writing
    std::ofstream outfile(filepath, std::ios::binary);
    if (!outfile.is_open()) {
      std::cerr << "[RawWriter] Failed to open file for writing: " << filepath << std::endl;
      return false;
    }

    // Write raw data
    // Assuming frame is contiguous. If not, might need to write row by row.
    if (frame.isContinuous()) {
      outfile.write(reinterpret_cast<const char*>(frame.data), frame.total() * frame.elemSize());
    } else {
      // Write row by row
      int row_size = frame.cols * frame.elemSize();
      for (int i = 0; i < frame.rows; ++i) {
        outfile.write(reinterpret_cast<const char*>(frame.ptr(i)), row_size);
      }
    }
    
    outfile.close();
    return true;
  } catch (const std::exception& e) {
    std::cerr << "[RawWriter] Exception writing RAW " << filename
              << ": " << e.what() << std::endl;
    return false;
  } catch (...) {
    std::cerr << "[RawWriter] Unknown error writing RAW " << filename << std::endl;
    return false;
  }
}

}  // namespace flir
