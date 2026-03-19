#include "system_monitor.h"
#include <fstream>
#include <sstream>
#include <filesystem>
#include <unistd.h>
#include <sys/sysinfo.h>
#include <dirent.h>
#include <algorithm>
#include <cmath>
#include <iostream>

namespace flir {

SystemMonitor::SystemMonitor(const std::string& data_path)
    : data_path_(data_path),
      last_global_cpu_{},
      last_core_cpus_{},
      last_net_stats_{},
      last_disk_stats_{} {}

SystemStats SystemMonitor::get_stats() {
  SystemStats stats;
  
  // CPU
  update_cpu_stats(stats);

  // RAM (Standard)
  uint64_t ram_used, ram_total;
  get_ram_stats(ram_used, ram_total);
  stats.ram_used_mb = ram_used;
  stats.ram_total_mb = ram_total;
  stats.ram_usage_percent = (ram_total > 0) ? (100.0f * ram_used / ram_total) : 0;

  // SWAP
  update_swap_stats(stats);

  // Temp
  stats.cpu_temperature_celsius = get_cpu_temperature();
  update_temperatures(stats);

  // Disk Usage (Data)
  stats.disk_usage_percent = get_disk_usage_percent();
  uint64_t disk_used, disk_total, disk_free;
  get_disk_stats(disk_used, disk_total, disk_free);
  stats.disk_used_gb = disk_used;
  stats.disk_total_gb = disk_total;
  stats.disk_free_gb = disk_free;

  // Disk Usage (Root)
  update_root_disk_stats(stats);

  // Disk I/O
  update_disk_io_stats(stats);

  // Network
  update_network_stats(stats);

  // Misc
  stats.uptime_seconds = get_uptime_seconds();
  stats.thread_count = get_thread_count();
  stats.gpu_usage_percent = get_gpu_usage();

  return stats;
}

float SystemMonitor::get_gpu_usage() {
  // TODO: Implement Jetson-specific GPU monitoring (tegra-stats or nv-smi)
  // For now, return 0.0f or a placeholder
  return 0.0f;
}

float SystemMonitor::get_cpu_usage() {
  // This is now handled internally by update_cpu_stats which tracks state
  // To keep API consistent, we trigger a stat update but just return the global val
  SystemStats s;
  update_cpu_stats(s);
  return s.cpu_usage_percent;
}

float SystemMonitor::get_ram_usage() {
  uint64_t used, total;
  get_ram_stats(used, total);
  return (total > 0) ? (100.0f * used / total) : 0;
}

void SystemMonitor::get_ram_stats(uint64_t& used_mb, uint64_t& total_mb) {
  struct sysinfo info;
  if (sysinfo(&info) == 0) {
    total_mb = info.totalram / (1024 * 1024);
    used_mb = (info.totalram - info.freeram - info.bufferram - info.sharedram) / (1024 * 1024);
  } else {
    total_mb = 0;
    used_mb = 0;
  }
}

float SystemMonitor::get_cpu_temperature() {
  std::ifstream temp_file("/sys/class/thermal/thermal_zone0/temp");
  if (temp_file.is_open()) {
    int temp_millidegrees;
    temp_file >> temp_millidegrees;
    return temp_millidegrees / 1000.0f;
  }
  return -1.0f;
}

void SystemMonitor::get_disk_stats(uint64_t& used_gb, uint64_t& total_gb, uint64_t& free_gb) {
  try {
    auto space_info = std::filesystem::space(data_path_);
    total_gb = space_info.capacity / (1024LL * 1024LL * 1024LL);
    free_gb = space_info.available / (1024LL * 1024LL * 1024LL);
    used_gb = total_gb - free_gb;
  } catch (...) {
    total_gb = 0; used_gb = 0; free_gb = 0;
  }
}

float SystemMonitor::get_disk_usage_percent() {
  uint64_t used, total, free;
  get_disk_stats(used, total, free);
  return (total > 0) ? (100.0f * used / total) : 0;
}

bool SystemMonitor::is_disk_critical(uint64_t threshold_gb) {
  uint64_t used, total, free;
  get_disk_stats(used, total, free);
  return free < threshold_gb;
}

uint64_t SystemMonitor::get_uptime_seconds() {
  struct sysinfo info;
  if (sysinfo(&info) == 0) return info.uptime;
  return 0;
}

int SystemMonitor::get_thread_count() {
  std::ifstream status_file("/proc/self/status");
  std::string line;
  while (std::getline(status_file, line)) {
    if (line.find("Threads:") == 0) {
      std::istringstream iss(line);
      std::string label;
      int count;
      iss >> label >> count;
      return count;
    }
  }
  return -1;
}

// =====================================================
// Private Helper Implementations
// =====================================================

SystemMonitor::CpuTicks SystemMonitor::parse_cpu_line(const std::string& line) {
  std::istringstream iss(line);
  std::string label;
  CpuTicks t = {};
  // cpu  user nice system idle iowait irq softirq steal guest guest_nice
  iss >> label >> t.user >> t.nice >> t.system >> t.idle >> t.iowait >> t.irq >> t.softirq >> t.steal;
  return t;
}

float SystemMonitor::calculate_cpu_percent(const CpuTicks& prev, const CpuTicks& curr) {
  uint64_t prev_idle = prev.idle + prev.iowait;
  uint64_t curr_idle = curr.idle + curr.iowait;

  uint64_t prev_non_idle = prev.user + prev.nice + prev.system + prev.irq + prev.softirq + prev.steal;
  uint64_t curr_non_idle = curr.user + curr.nice + curr.system + curr.irq + curr.softirq + curr.steal;

  uint64_t prev_total = prev_idle + prev_non_idle;
  uint64_t curr_total = curr_idle + curr_non_idle;

  uint64_t total_d = curr_total - prev_total;
  uint64_t idle_d = curr_idle - prev_idle;

  if (total_d == 0) return 0.0f;
  return (float)(total_d - idle_d) / total_d * 100.0f;
}

void SystemMonitor::update_cpu_stats(SystemStats& stats) {
  std::ifstream file("/proc/stat");
  std::string line;
  
  while (std::getline(file, line)) {
    if (line.find("cpu") != 0) continue;

    if (line.find("cpu ") == 0) {
      // Global CPU
      CpuTicks curr = parse_cpu_line(line);
      stats.cpu_usage_percent = calculate_cpu_percent(last_global_cpu_, curr);
      last_global_cpu_ = curr;
    } else {
      // Per-core CPU (cpu0, cpu1...)
      std::string label = line.substr(0, line.find(' '));
      int core_id = std::stoi(label.substr(3));
      
      CpuTicks curr = parse_cpu_line(line);
      float usage = 0.0f;
      
      if (last_core_cpus_.count(core_id)) {
        usage = calculate_cpu_percent(last_core_cpus_[core_id], curr);
      }
      last_core_cpus_[core_id] = curr;
      
      stats.core_usages.push_back({core_id, usage});
    }
  }
}

void SystemMonitor::update_network_stats(SystemStats& stats) {
  std::ifstream file("/proc/net/dev");
  std::string line;
  auto now = std::chrono::steady_clock::now();

  // Skip headers
  std::getline(file, line);
  std::getline(file, line);

  while (std::getline(file, line)) {
    size_t colon = line.find(':');
    if (colon == std::string::npos) continue;

    std::string iface = line.substr(0, colon);
    // Trim whitespace
    iface.erase(0, iface.find_first_not_of(" \t"));
    iface.erase(iface.find_last_not_of(" \t") + 1);

    // Filter interesting interfaces
    if (iface.rfind("lo", 0) == 0) continue; // Skip loopback

    std::istringstream iss(line.substr(colon + 1));
    uint64_t r_bytes, r_packets, r_errs, r_drop, r_fifo, r_frame, r_compressed, r_multicast;
    uint64_t t_bytes;
    // fields: rx_bytes packets errs drop fifo frame compressed multicast | tx_bytes ...
    iss >> r_bytes >> r_packets >> r_errs >> r_drop >> r_fifo >> r_frame >> r_compressed >> r_multicast >> t_bytes;

    NetworkStats ns;
    ns.interface = iface;
    ns.rx_bytes = r_bytes;
    ns.tx_bytes = t_bytes;
    ns.rx_speed_bps = 0;
    ns.tx_speed_bps = 0;

    if (last_net_stats_.count(iface)) {
      auto& prev = last_net_stats_[iface];
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - prev.timestamp).count();
      if (ms > 0) {
        ns.rx_speed_bps = (r_bytes - prev.rx_bytes) * 1000 / ms;
        ns.tx_speed_bps = (t_bytes - prev.tx_bytes) * 1000 / ms;
      }
    }

    last_net_stats_[iface] = {r_bytes, t_bytes, now};
    stats.network_stats.push_back(ns);
  }
}

void SystemMonitor::update_disk_io_stats(SystemStats& stats) {
  std::ifstream file("/proc/diskstats");
  std::string line;
  auto now = std::chrono::steady_clock::now();

  while (std::getline(file, line)) {
    std::istringstream iss(line);
    int major, minor;
    std::string dev_name;
    uint64_t r_ios, r_merges, r_sectors, r_ticks;
    uint64_t w_ios, w_merges, w_sectors, w_ticks;
    
    iss >> major >> minor >> dev_name 
        >> r_ios >> r_merges >> r_sectors >> r_ticks 
        >> w_ios >> w_merges >> w_sectors >> w_ticks;

    // Filter: physical disks often nvme* or sd* but not partitions (usually end in digits, but nvme0n1 is whole, nvme0n1p1 is part)
    // Simple heuristic: accept nvme0n1, sda, sdb. Ignore loop, ram.
    // Better: check if it ends in a digit? No, sda1 ends in digit.
    // Standard: sd[a-z], nvme[0-9]n[1-9].
    
    bool is_drive = false;
    if (dev_name.find("nvme") == 0 && dev_name.find("p") == std::string::npos) is_drive = true;
    else if (dev_name.find("sd") == 0 && !isdigit(dev_name.back())) is_drive = true;
    
    if (!is_drive) continue;

    DiskIOStats ds;
    ds.device = dev_name;
    ds.read_bytes = r_sectors * 512;
    ds.write_bytes = w_sectors * 512;
    ds.read_speed_bps = 0;
    ds.write_speed_bps = 0;

    if (last_disk_stats_.count(dev_name)) {
      auto& prev = last_disk_stats_[dev_name];
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - prev.timestamp).count();
      if (ms > 0) {
        // Check for overflow/reset? Assuming monotonic
        if (r_sectors >= prev.read_sectors)
            ds.read_speed_bps = (r_sectors - prev.read_sectors) * 512 * 1000 / ms;
        if (w_sectors >= prev.write_sectors)
            ds.write_speed_bps = (w_sectors - prev.write_sectors) * 512 * 1000 / ms;
      }
    }

    last_disk_stats_[dev_name] = {r_sectors, w_sectors, now};
    stats.disk_io_stats.push_back(ds);
  }
}

void SystemMonitor::update_temperatures(SystemStats& stats) {
  // Scan /sys/class/thermal/
  try {
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/thermal")) {
      if (entry.path().filename().string().find("thermal_zone") == 0) {
        // Skip zone0 as it's usually CPU and handled separately (or duplicative)
        // Actually let's just gather all of them into extra
        std::string temp_path = entry.path() / "temp";
        std::ifstream f(temp_path);
        if (f.is_open()) {
          int t;
          f >> t;
          stats.extra_temperatures.push_back(t / 1000.0f);
        }
      }
    }
  } catch (...) {}
}

void SystemMonitor::update_swap_stats(SystemStats& stats) {
  struct sysinfo info;
  if (sysinfo(&info) == 0) {
    stats.swap_total_mb = info.totalswap / (1024 * 1024);
    stats.swap_used_mb = (info.totalswap - info.freeswap) / (1024 * 1024);
    stats.swap_usage_percent = (stats.swap_total_mb > 0) 
        ? (100.0f * stats.swap_used_mb / stats.swap_total_mb) : 0.0f;
  } else {
    stats.swap_total_mb = 0;
    stats.swap_used_mb = 0;
    stats.swap_usage_percent = 0;
  }
}

void SystemMonitor::update_root_disk_stats(SystemStats& stats) {
  try {
    auto space = std::filesystem::space("/");
    stats.root_total_gb = space.capacity / (1024LL * 1024LL * 1024LL);
    stats.root_free_gb = space.available / (1024LL * 1024LL * 1024LL);
    stats.root_used_gb = stats.root_total_gb - stats.root_free_gb;
    stats.root_usage_percent = (stats.root_total_gb > 0) 
        ? (100.0f * stats.root_used_gb / stats.root_total_gb) : 0.0f;
  } catch (...) {
    stats.root_total_gb = 0;
  }
}

}  // namespace flir
