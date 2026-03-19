#include "timestamp.h"
#include <algorithm>
#include <vector>
#include <iostream>

namespace flir {

int64_t TimestampExtractor::clock_offset_us_ = 0;

// Helper to remove emulation prevention bytes (00 00 03 -> 00 00)
static std::vector<uint8_t> remove_emulation_prevention(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out;
    out.reserve(size);
    for (size_t i = 0; i < size; ++i) {
        if (i < size - 2 && data[i] == 0x00 && data[i+1] == 0x00 && data[i+2] == 0x03) {
            out.push_back(0x00);
            out.push_back(0x00);
            i += 2; // Skip the 03
        } else {
            out.push_back(data[i]);
        }
    }
    return out;
}

uint64_t TimestampExtractor::extract_timestamp_from_h264_buffer(const uint8_t* data, size_t size) {
  // UUID for FLIR Timestamp SEI message
  // CD D8 54 88 27 E0 43 56 AA 37 4E DA 44 E3 33 79
  static const uint8_t FLIR_UUID[] = {
    0xCD, 0xD8, 0x54, 0x88, 0x27, 0xE0, 0x43, 0x56, 
    0xAA, 0x37, 0x4E, 0xDA, 0x44, 0xE3, 0x33, 0x79
  };

  size_t offset = 0;
  while (offset < size - 4) {
    // Find start code 00 00 01
    bool start_found = false;
    while (offset < size - 3) {
      if (data[offset] == 0x00 && data[offset+1] == 0x00 && data[offset+2] == 0x01) {
        start_found = true;
        break;
      }
      offset++;
    }
    if (!start_found) break;
    
    size_t nal_start = offset + 3;
    uint8_t nal_type = data[nal_start] & 0x1F;
    
    // Find end of NAL
    size_t next_start = size;
    for (size_t k = nal_start + 1; k < size - 3; ++k) {
      if (data[k] == 0x00 && data[k+1] == 0x00 && data[k+2] == 0x01) {
        next_start = k;
        if (k > 0 && data[k-1] == 0x00) next_start--;
        break;
      }
    }
    
    if (nal_type == 6) { // SEI
      size_t payload_offset = nal_start + 1; 
      size_t payload_len = next_start - payload_offset;
      
      std::vector<uint8_t> rbsp = remove_emulation_prevention(&data[payload_offset], payload_len);
      
      size_t idx = 0;
      while (idx < rbsp.size() - 1) { 
        int payloadType = 0;
        while (idx < rbsp.size() && rbsp[idx] == 0xFF) {
          payloadType += 0xFF;
          idx++;
        }
        if (idx >= rbsp.size()) break;
        payloadType += rbsp[idx++];
        
        int payloadSize = 0;
        while (idx < rbsp.size() && rbsp[idx] == 0xFF) {
          payloadSize += 0xFF;
          idx++;
        }
        if (idx >= rbsp.size()) break;
        payloadSize += rbsp[idx++];
        
        if (idx + payloadSize > rbsp.size()) break;
        
        if (payloadType == 5) { // User Data Unregistered
          if (payloadSize >= 16 + 10) { // UUID (16) + Data (need at least ~10 bytes)
            bool uuid_match = true;
            for (int k = 0; k < 16; ++k) {
              if (rbsp[idx + k] != FLIR_UUID[k]) {
                uuid_match = false;
                break;
              }
            }
            
            if (uuid_match) {
              // Found the correct SEI!
              // Timestamp is at offset 4 after UUID, 6 bytes, Little Endian, Nanoseconds
              size_t data_start = idx + 16;
              size_t ts_offset = data_start + 4;
              
              uint64_t timestamp_ns = 0;
              for (int k = 0; k < 6; ++k) {
                timestamp_ns |= (static_cast<uint64_t>(rbsp[ts_offset + k]) << (k * 8));
              }
              
              return timestamp_ns;
            }
          }
        }
        
        idx += payloadSize;
        if (idx < rbsp.size() && rbsp[idx] == 0x80) break; 
      }
    }
    offset = next_start;
  }
  return 0;
}

uint64_t TimestampExtractor::extract_timestamp(const std::vector<uint8_t>& frame_data) {
  return extract_timestamp_from_h264_buffer(frame_data.data(), frame_data.size());
}

uint64_t TimestampExtractor::extract_timestamp(const cv::Mat& mat) {
  // Legacy method - unlikely to work with decoded frames but kept for API compatibility
  // If mat.data contains raw H.264 (unlikely), this might work.
  if (mat.empty()) {
    return 0;
  }
  std::vector<uint8_t> data(mat.data, mat.data + mat.total() * mat.elemSize());
  return extract_timestamp(data);
}

int64_t TimestampExtractor::calculate_clock_offset(uint64_t camera_timestamp_us) {
  uint64_t system_time_us = get_system_time_us();
  clock_offset_us_ = static_cast<int64_t>(camera_timestamp_us) - static_cast<int64_t>(system_time_us);
  return clock_offset_us_;
}

uint64_t TimestampExtractor::get_system_time_us() {
  auto now = std::chrono::high_resolution_clock::now();
  auto duration = now.time_since_epoch();
  return std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
}

}  // namespace flir