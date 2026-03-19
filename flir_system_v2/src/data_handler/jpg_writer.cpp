#include "data_handler.h"
#include <filesystem>
#include <sstream>

namespace flir {

JPGWriter::JPGWriter(const std::string& output_dir)
    : output_dir_(output_dir) {
  // Ensure output directory and subdirectories exist
  try {
    std::cerr << "[JPGWriter] Creating JPG snapshot directory: " << output_dir << std::endl;
    std::filesystem::create_directories(output_dir);

    // Create RGB and THERMAL subdirectories
    std::filesystem::path rgb_dir = std::filesystem::path(output_dir) / "RGB";
    std::filesystem::path thermal_dir = std::filesystem::path(output_dir) / "THERMAL";
    std::filesystem::create_directories(rgb_dir);
    std::filesystem::create_directories(thermal_dir);

    std::cerr << "[JPGWriter] JPG directory created successfully" << std::endl;
  } catch (const std::exception& e) {
    std::cerr << "[JPGWriter] Exception creating directory: " << e.what() << std::endl;
  } catch (...) {
    std::cerr << "[JPGWriter] Unknown error creating directory" << std::endl;
  }
}

bool JPGWriter::write_frame(const cv::Mat& frame,
                            const FrameMetadata& metadata,
                            const std::string& custom_name) {
  if (frame.empty()) {
    std::cerr << "[JPGWriter] Frame is empty, cannot write JPG" << std::endl;
    return false;
  }

  std::string filename;
  if (!custom_name.empty()) {
    filename = custom_name;
  } else {
    filename = build_frame_filename_stem(metadata) + ".jpg";
  }

  // Determine subdirectory based on camera type
  std::string subdir = (metadata.camera_type == "THERMAL") ? "THERMAL" : "RGB";
  std::string filepath = output_dir_ + "/" + subdir + "/" + filename;

  try {
    // Optional: Set JPEG quality (0-100), default is 95. 
    // std::vector<int> compression_params;
    // compression_params.push_back(cv::IMWRITE_JPEG_QUALITY);
    // compression_params.push_back(95);

    bool success = cv::imwrite(filepath, frame); //, compression_params);

    if (!success) {
      std::cerr << "[JPGWriter] cv::imwrite returned false for: " << filename << std::endl;
    }

    return success;
  } catch (const std::exception& e) {
    std::cerr << "[JPGWriter] Exception writing JPG " << filename
              << ": " << e.what() << std::endl;
    return false;
  } catch (...) {
    std::cerr << "[JPGWriter] Unknown error writing JPG " << filename << std::endl;
    return false;
  }
}

}  // namespace flir
