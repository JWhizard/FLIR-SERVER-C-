#pragma once

#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <chrono>

namespace flir {

struct CoreUsage {
  int core_id;
  float usage_percent;
};

struct NetworkStats {
  std::string interface;
  uint64_t rx_bytes;
  uint64_t tx_bytes;
  uint64_t rx_speed_bps; // Bytes per second
  uint64_t tx_speed_bps; // Bytes per second
};

struct DiskIOStats {
  std::string device;
  uint64_t read_bytes;
  uint64_t write_bytes;
  uint64_t read_speed_bps; // Bytes per second
  uint64_t write_speed_bps; // Bytes per second
};

/**
 * @struct SystemStats
 * System resource statistics
 */
struct SystemStats {
  // CPU
  float cpu_usage_percent;         // Global 0-100%
  std::vector<CoreUsage> core_usages; 

  // RAM & SWAP
  float ram_usage_percent;         // 0-100%
  uint64_t ram_used_mb;            // RAM used in MB
  uint64_t ram_total_mb;           // Total RAM in MB
  float swap_usage_percent;        // 0-100%
  uint64_t swap_used_mb;
  uint64_t swap_total_mb;

  // GPU & Temp
  float gpu_usage_percent;         // GPU usage (if available)
  float cpu_temperature_celsius;   // Main CPU temperature
  std::vector<float> extra_temperatures; // Additional thermal zones

  // Storage (Data Partition)
  float disk_usage_percent;        
  uint64_t disk_used_gb;           
  uint64_t disk_total_gb;          
  uint64_t disk_free_gb;           

  // Storage (Root Partition)
  float root_usage_percent;
  uint64_t root_used_gb;
  uint64_t root_total_gb;
  uint64_t root_free_gb;

  // Disk I/O
  std::vector<DiskIOStats> disk_io_stats;

  // Network
  std::vector<NetworkStats> network_stats;

  // Misc
  uint64_t uptime_seconds;         // System uptime
  int thread_count;                // Number of threads
};

/**
 * @class SystemMonitor
 * Monitors system resource usage and performance
 */
class SystemMonitor {
 public:
  /**
   * @brief Constructor
   * @param data_path Path to monitor for disk usage (e.g., /media/imsel/4TBSSD/Data)
   */
  SystemMonitor(const std::string& data_path = "/media/imsel/4TBSSD/Data/");

  /**
   * @brief Get current system statistics
   */
  SystemStats get_stats();

  // ... existing specialized getters can remain ...
  float get_cpu_usage();
  float get_ram_usage();
  void get_ram_stats(uint64_t& used_mb, uint64_t& total_mb);
  float get_cpu_temperature();
  void get_disk_stats(uint64_t& used_gb, uint64_t& total_gb, uint64_t& free_gb);
  float get_disk_usage_percent();
  bool is_disk_critical(uint64_t threshold_gb = 50);
  uint64_t get_uptime_seconds();
  int get_thread_count();
  
  /**
   * @brief Get GPU usage percent (placeholder for Jetson integration)
   */
  float get_gpu_usage();

 private:
  std::string data_path_;
  
  // CPU State
  struct CpuTicks {
    uint64_t user;
    uint64_t nice;
    uint64_t system;
    uint64_t idle;
    uint64_t iowait;
    uint64_t irq;
    uint64_t softirq;
    uint64_t steal;
  };
  CpuTicks last_global_cpu_;
  std::map<int, CpuTicks> last_core_cpus_; // core_id -> ticks

  // Network State
  struct NetState {
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    std::chrono::steady_clock::time_point timestamp;
  };
  std::map<std::string, NetState> last_net_stats_;

  // Disk I/O State
  struct DiskState {
    uint64_t read_sectors;
    uint64_t write_sectors;
    std::chrono::steady_clock::time_point timestamp;
  };
  std::map<std::string, DiskState> last_disk_stats_;

  // Helper methods
  CpuTicks parse_cpu_line(const std::string& line);
  float calculate_cpu_percent(const CpuTicks& prev, const CpuTicks& curr);
  void update_cpu_stats(SystemStats& stats);
  void update_network_stats(SystemStats& stats);
  void update_disk_io_stats(SystemStats& stats);
  void update_temperatures(SystemStats& stats);
  void update_swap_stats(SystemStats& stats);
  void update_root_disk_stats(SystemStats& stats);
};

}  // namespace flir
