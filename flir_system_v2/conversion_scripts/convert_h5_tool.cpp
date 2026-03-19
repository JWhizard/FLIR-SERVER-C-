//converts to jpg files. 
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <opencv2/opencv.hpp>
#include <H5Cpp.h>

namespace fs = std::filesystem;
using namespace H5;

// Helper to read a dataset into cv::Mat and extract timestamp
bool read_frame(Group& group, const std::string& name, cv::Mat& out_img, uint64_t& out_ts_ms) {
    try {
        DataSet dataset = group.openDataSet(name);
        DataSpace dataspace = dataset.getSpace();
        
        // Get dimensions
        int rank = dataspace.getSimpleExtentNdims();
        std::vector<hsize_t> dims(rank);
        dataspace.getSimpleExtentDims(dims.data(), NULL);
        
        if (rank != 3) return false;
        
        hsize_t height = dims[0];
        hsize_t width = dims[1];
        hsize_t channels = dims[2];
        
        // Create Mat
        int type = (channels == 3) ? CV_8UC3 : CV_8UC1;
        out_img.create(height, width, type);
        
        // Read image data
        dataset.read(out_img.data, PredType::NATIVE_UINT8);

        // Read timestamp_ms attribute
        out_ts_ms = 0;
        try {
            if (dataset.attrExists("timestamp_ms")) {
                Attribute attr = dataset.openAttribute("timestamp_ms");
                attr.read(PredType::NATIVE_UINT64, &out_ts_ms);
            }
        } catch (const Exception& e) {
            // Attribute might not exist or be readable
        }

        return true;
    } catch (const Exception& e) {
        std::cerr << "Error reading dataset " << name << ": " << e.getDetailMsg() << std::endl;
        return false;
    }
}

void process_group(H5File& file, const std::string& group_name, const fs::path& output_dir, int limit) {
    try {
        Group group = file.openGroup(group_name);
        hsize_t num_objs = group.getNumObjs();
        
        std::cout << "Processing group /" << group_name << "..." << std::endl;
        
        int converted = 0;
        for (hsize_t i = 0; i < num_objs && converted < limit; ++i) {
            std::string name = group.getObjnameByIdx(i);
            
            if (name.find("frame_") != 0) continue;
            
            cv::Mat img;
            uint64_t ts_ms = 0;
            if (read_frame(group, name, img, ts_ms)) {
                // Construct output filename with timestamp
                // Format: GROUP_frame_ID_msTIMESTAMP.jpg
                std::string filename = group_name + "_" + name;
                if (ts_ms > 0) {
                    filename += "_ms" + std::to_string(ts_ms);
                }
                filename += ".jpg";
                
                fs::path out_path = output_dir / filename;
                
                if (cv::imwrite(out_path.string(), img)) {
                    std::cout << "  Saved: " << filename << std::endl;
                    converted++;
                }
            }
        }
    } catch (const Exception& e) {
        std::cerr << "Skipping group /" << group_name << " (Not found)" << std::endl;
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <h5_directory_or_file> [limit_per_group]" << std::endl;
        return 1;
    }

    fs::path input_path(argv[1]);
    int limit = (argc >= 3) ? std::stoi(argv[2]) : 5;

    fs::path h5_file_path;
    if (fs::is_directory(input_path)) {
        h5_file_path = input_path / "data.h5";
    } else {
        h5_file_path = input_path;
    }

    if (!fs::exists(h5_file_path)) {
        std::cerr << "Error: HDF5 file not found at " << h5_file_path << std::endl;
        return 1;
    }

    // Create output directory
    fs::path output_dir = h5_file_path.parent_path();

    try {
        std::cout << "Opening " << h5_file_path << "..." << std::endl;
        Exception::dontPrint(); // Suppress automatic HDF5 error printing
        
        H5File file(h5_file_path.string(), H5F_ACC_RDONLY);
        
        process_group(file, "RGB", output_dir, limit);
        process_group(file, "THERMAL", output_dir, limit);
        
        std::cout << "Done." << std::endl;
        
    } catch (const Exception& e) {
        std::cerr << "HDF5 Error: " << e.getDetailMsg() << std::endl;
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return 1;
    }

    return 0;
}