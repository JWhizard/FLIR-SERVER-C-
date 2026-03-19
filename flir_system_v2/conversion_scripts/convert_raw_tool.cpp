//converts to jpg  files
#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <filesystem>
#include <opencv2/opencv.hpp>
#include <algorithm>

namespace fs = std::filesystem;

// Define known resolutions to check against file size
struct Resolution {
    int width;
    int height;
    std::string name;
};

std::vector<Resolution> common_res = {
    {640, 512, "Thermal_FLIR"},
    {1920, 1080, "RGB_FHD"},
    {640, 480, "VGA"},
    {1280, 720, "HD"},
    {1280, 960, "RGB_4_3"}
};

bool convert_file(const fs::path& path, int& rgb_count, int& thermal_count, int limit) {
    std::string filename = path.filename().string();
    
    // Heuristic: guess type based on path/filename to manage limits
    // The DataHandler uses "RGB" and "THERMAL" folders
    bool is_thermal = (path.string().find("THERMAL") != std::string::npos) || (filename.find("THERMAL") != std::string::npos);
    bool is_rgb = (path.string().find("RGB") != std::string::npos) || (filename.find("RGB") != std::string::npos);
    
    // If we can't determine, assume based on what quota we have left, or just process it.
    
    if (is_thermal && thermal_count >= limit) return false;
    if (is_rgb && rgb_count >= limit) return false;

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Failed to open: " << path << std::endl;
        return false;
    }

    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);

    if (size <= 0) return false;

    int width = 0, height = 0;
    bool found = false;

    // Match file size to resolution (W * H * 3 channels)
    for (const auto& res : common_res) {
        if (size == res.width * res.height * 3) {
            width = res.width;
            height = res.height;
            found = true;
            break;
        }
    }

    if (!found) {
        // If not found, it might be not fully written or a different format
        // Try to see if it matches exactly one of the known ones if we assume 1 channel? 
        // But the system writes BGR (3 channel), so strict check is safer.
        return false;
    }

    // Read data
    std::vector<char> buffer(size);
    if (!file.read(buffer.data(), size)) {
        std::cerr << "Failed to read data: " << path << std::endl;
        return false;
    }

    // Create OpenCV Mat (8-bit, 3-channel)
    cv::Mat raw_img(height, width, CV_8UC3, buffer.data());
    
    // Output file path: same dir, .jpg extension
    fs::path out_path = path.parent_path() / (path.stem().string() + ".jpg");
    
    if (cv::imwrite(out_path.string(), raw_img)) {
        std::cout << "Converted: " << filename << " [" << width << "x" << height << "] -> " << out_path.filename() << std::endl;
        
        if (is_thermal) thermal_count++;
        else if (is_rgb) rgb_count++;
        else {
            // If unknown, increment both or just one to avoid infinite loops if limits are strict
            // (Not critical for a simple script)
        }
        return true;
    } else {
        std::cerr << "Failed to write JPG: " << out_path << std::endl;
        return false;
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <input_directory> [limit_per_type]" << std::endl;
        return 1;
    }

    fs::path input_dir(argv[1]);
    int limit = (argc >= 3) ? std::stoi(argv[2]) : 5;

    if (!fs::exists(input_dir) || !fs::is_directory(input_dir)) {
        std::cerr << "Invalid directory: " << input_dir << std::endl;
        return 1;
    }

    int rgb_converted = 0;
    int thermal_converted = 0;

    std::vector<fs::path> files;
    
    // 1. Gather all .raw files recursively
    try {
        for (const auto& entry : fs::recursive_directory_iterator(input_dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".raw") {
                files.push_back(entry.path());
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "Error scanning directory: " << e.what() << std::endl;
        return 1;
    }

    // 2. Sort alphabetically (usually chronological for timestamps)
    std::sort(files.begin(), files.end());

    std::cout << "Found " << files.size() << " raw files. Converting first " << limit << " of each type..." << std::endl;

    // 3. Convert
    for (const auto& f : files) {
        // Check if we are done
        if (rgb_converted >= limit && thermal_converted >= limit) break;
        
        convert_file(f, rgb_converted, thermal_converted, limit);
    }

    std::cout << "Finished. Converted " << rgb_converted << " RGB and " << thermal_converted << " Thermal images." << std::endl;
    return 0;
}
