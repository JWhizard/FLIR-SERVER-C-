#include "data_handler.h"
#include <H5Cpp.h>
#include <sstream>
#include <iomanip>

namespace flir {

H5Writer::H5Writer(const std::string& output_path)
    : output_path_(output_path),
      h5_file_(nullptr),
      frame_count_(0),
      is_open_(false) {
  // Create or open HDF5 file
  try {
    std::cerr << "[H5Writer] Creating HDF5 file: " << output_path << std::endl;
    H5::H5File* file = new H5::H5File(output_path, H5F_ACC_TRUNC);
    h5_file_ = file;
    is_open_ = true;
    std::cerr << "[H5Writer] HDF5 file created successfully" << std::endl;

    // Pre-create groups to avoid race conditions in worker threads
    try {
      file->createGroup("/RGB");
      file->createGroup("/THERMAL");
      std::cerr << "[H5Writer] Pre-created HDF5 groups: /RGB, /THERMAL" << std::endl;
    } catch (const H5::Exception& e) {
      std::cerr << "[H5Writer] Warning: Failed to pre-create groups: " << e.getDetailMsg() << std::endl;
    }
  } catch (const H5::Exception& e) {
    std::cerr << "[H5Writer] Failed to create HDF5 file: " << e.getDetailMsg() << std::endl;
    is_open_ = false;
  } catch (const std::exception& e) {
    std::cerr << "[H5Writer] Exception creating HDF5 file: " << e.what() << std::endl;
    is_open_ = false;
  } catch (...) {
    std::cerr << "[H5Writer] Unknown error creating HDF5 file" << std::endl;
    is_open_ = false;
  }
}

H5Writer::~H5Writer() {
  close();
}

bool H5Writer::write_frame(const cv::Mat& frame, const FrameMetadata& metadata) {
  if (!is_open_) {
    std::cerr << "[H5Writer] File not open, cannot write frame" << std::endl;
    return false;
  }

  std::lock_guard<std::mutex> lock(write_mutex_);

  try {
    H5::H5File* file = static_cast<H5::H5File*>(h5_file_);

    // Create dataset name based on frame ID and camera type
    std::ostringstream oss;
    oss << "/" << metadata.camera_type << "/frame_"
        << std::setfill('0') << std::setw(6) << metadata.frame_id;
    std::string dataset_name = oss.str();

    // Debug: log frame dimensions
    if (metadata.frame_id % 30 == 0) {
      std::cerr << "[H5Writer] Writing frame " << metadata.frame_id
                << " (" << metadata.camera_type << ") to " << dataset_name
                << " [" << frame.rows << "x" << frame.cols << "x" << frame.channels() << "]"
                << std::endl;
    }

    // Convert frame to HDF5-compatible format
    hsize_t dims[3] = {(hsize_t)frame.rows, (hsize_t)frame.cols, (hsize_t)frame.channels()};
    H5::DataSpace dataspace(3, dims);

    H5::DataType datatype(H5::PredType::NATIVE_UINT8);

    // Create and write dataset
    H5::DataSet dataset =
        file->createDataSet(dataset_name, datatype, dataspace);

    dataset.write(frame.data, H5::PredType::NATIVE_UINT8);

    // Write metadata as attributes
    H5::Attribute attr_timestamp = dataset.createAttribute(
        "timestamp_ms", H5::PredType::NATIVE_UINT64,
        H5::DataSpace(H5S_SCALAR));
    attr_timestamp.write(H5::PredType::NATIVE_UINT64, &metadata.timestamp_ms);

    H5::Attribute attr_exposure = dataset.createAttribute(
        "exposure_us", H5::PredType::NATIVE_FLOAT,
        H5::DataSpace(H5S_SCALAR));
    attr_exposure.write(H5::PredType::NATIVE_FLOAT, &metadata.exposure_us);

    H5::Attribute attr_zoom = dataset.createAttribute(
        "zoom", H5::PredType::NATIVE_FLOAT,
        H5::DataSpace(H5S_SCALAR));
    attr_zoom.write(H5::PredType::NATIVE_FLOAT, &metadata.zoom);

    H5::Attribute attr_pan = dataset.createAttribute(
        "pan", H5::PredType::NATIVE_FLOAT,
        H5::DataSpace(H5S_SCALAR));
    attr_pan.write(H5::PredType::NATIVE_FLOAT, &metadata.pan);

    H5::Attribute attr_tilt = dataset.createAttribute(
        "tilt", H5::PredType::NATIVE_FLOAT,
        H5::DataSpace(H5S_SCALAR));
    attr_tilt.write(H5::PredType::NATIVE_FLOAT, &metadata.tilt);

    H5::Attribute attr_latency = dataset.createAttribute(
        "latency_ms", H5::PredType::NATIVE_DOUBLE,
        H5::DataSpace(H5S_SCALAR));
    attr_latency.write(H5::PredType::NATIVE_DOUBLE, &metadata.latency_ms);

    // Write frame ID attribute
    uint32_t frame_id = metadata.frame_id;
    H5::Attribute attr_frame_id = dataset.createAttribute(
        "frame_id", H5::PredType::NATIVE_UINT32,
        H5::DataSpace(H5S_SCALAR));
    attr_frame_id.write(H5::PredType::NATIVE_UINT32, &frame_id);

    frame_count_++;
    return true;
  } catch (const H5::Exception& e) {
    std::cerr << "[H5Writer] HDF5 exception writing frame " << metadata.frame_id
              << ": " << e.getDetailMsg() << std::endl;
    return false;
  } catch (const std::exception& e) {
    std::cerr << "[H5Writer] Exception writing frame " << metadata.frame_id
              << ": " << e.what() << std::endl;
    return false;
  } catch (...) {
    std::cerr << "[H5Writer] Unknown error writing frame " << metadata.frame_id << std::endl;
    return false;
  }
}

void H5Writer::close() {
  if (is_open_ && h5_file_) {
    try {
      std::cerr << "[H5Writer] Closing HDF5 file, frames written: " << frame_count_ << std::endl;
      H5::H5File* file = static_cast<H5::H5File*>(h5_file_);
      file->close();
      delete file;
      std::cerr << "[H5Writer] HDF5 file closed successfully" << std::endl;
    } catch (const H5::Exception& e) {
      std::cerr << "[H5Writer] Error closing HDF5 file: " << e.getDetailMsg() << std::endl;
    } catch (const std::exception& e) {
      std::cerr << "[H5Writer] Exception closing HDF5 file: " << e.what() << std::endl;
    } catch (...) {
      std::cerr << "[H5Writer] Unknown error closing HDF5 file" << std::endl;
    }
    h5_file_ = nullptr;
    is_open_ = false;
  }
}

}  // namespace flir
