#include "data_handler.h"
#include <filesystem>
#include <sstream>

namespace flir {

PNGWriter::PNGWriter(const std::string& output_dir)
    : output_dir_(output_dir) {
  // Ensure output directory and subdirectories exist
  try {
    std::cerr << "[PNGWriter] Creating PNG snapshot directory: " << output_dir << std::endl;
    std::filesystem::create_directories(output_dir);

    // Create RGB and THERMAL subdirectories
    std::filesystem::path rgb_dir = std::filesystem::path(output_dir) / "RGB";
    std::filesystem::path thermal_dir = std::filesystem::path(output_dir) / "THERMAL";
    std::filesystem::create_directories(rgb_dir);
    std::filesystem::create_directories(thermal_dir);

    std::cerr << "[PNGWriter] PNG directory created successfully" << std::endl;
  } catch (const std::exception& e) {
    std::cerr << "[PNGWriter] Exception creating directory: " << e.what() << std::endl;
  } catch (...) {
    std::cerr << "[PNGWriter] Unknown error creating directory" << std::endl;
  }
}

bool PNGWriter::write_frame(const cv::Mat& frame,
                            const FrameMetadata& metadata,
                            const std::string& custom_name) {
  if (frame.empty()) {
    std::cerr << "[PNGWriter] Frame is empty, cannot write PNG" << std::endl;
    return false;
  }

  std::string filename;
  if (!custom_name.empty()) {
    filename = custom_name;
  } else {
    filename = build_frame_filename_stem(metadata) + ".png";
  }

  // Determine subdirectory based on camera type
  std::string subdir = (metadata.camera_type == "THERMAL") ? "THERMAL" : "RGB";
  std::string filepath = output_dir_ + "/" + subdir + "/" + filename;

  try {
    std::cerr << "[PNGWriter] Writing PNG: " << filepath
              << " [" << frame.rows << "x" << frame.cols << "x" << frame.channels() << "]" << std::endl;

    bool success = cv::imwrite(filepath, frame);

    if (success) {
      std::cerr << "[PNGWriter] PNG written successfully: " << filename << std::endl;
    } else {
      std::cerr << "[PNGWriter] cv::imwrite returned false for: " << filename << std::endl;
    }

    return success;
  } catch (const std::exception& e) {
    std::cerr << "[PNGWriter] Exception writing PNG " << filename
              << ": " << e.what() << std::endl;
    return false;
  } catch (...) {
    std::cerr << "[PNGWriter] Unknown error writing PNG " << filename << std::endl;
    return false;
  }
}

}  // namespace flir
