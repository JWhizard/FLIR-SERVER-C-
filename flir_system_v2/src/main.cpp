#include <cstdlib>
#include <iostream>
#include <string>
#include <memory>
#include <thread>
#include <signal.h>
#include <chrono>
#include <stdexcept>
#include <boost/asio.hpp>
#include "camera_driver/camera_driver.h"
#include "data_handler/data_handler.h"
#include "web_server/web_server.h"
#include "utils/logger.h"
#include "utils/system_monitor.h"

using namespace flir;

// Global variables for signal handling
std::shared_ptr<Logger> g_logger;
std::atomic<bool> g_shutdown_requested(false);

void signal_handler(int sig) {
  if (g_logger) {
    g_logger->info("Received signal " + std::to_string(sig) + ", initiating shutdown...");
  }
  g_shutdown_requested = true;
}

double parse_save_fps_or_throw(int argc, char* argv[]) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg != "--save-fps") {
      continue;
    }

    if (i + 1 >= argc) {
      throw std::invalid_argument("Missing value for --save-fps");
    }

    std::size_t consumed = 0;
    const std::string value = argv[++i];
    double save_fps = 0.0;
    try {
      save_fps = std::stod(value, &consumed);
    } catch (const std::exception&) {
      throw std::invalid_argument("Invalid value for --save-fps: " + value);
    }
    if (consumed != value.size() || save_fps <= 0.0) {
      throw std::invalid_argument("Invalid value for --save-fps: " + value);
    }

    return save_fps;
  }

  return 0.0;
}

int main(int argc, char* argv[]) {
  // Setup logger
  g_logger = std::make_shared<Logger>("Main", "flir_system.log");
  g_logger->info("FLIR Camera System v2 starting...");

  try {
    // Setup signal handlers
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    const double save_fps = parse_save_fps_or_throw(argc, argv);
    if (save_fps > 0.0) {
      g_logger->info("Save rate limited to " + std::to_string(save_fps) + " FPS per camera stream");
    } else {
      g_logger->info("Save rate limit disabled: recording at incoming stream rate");
    }

    // Parse retry interval
    int retry_seconds = 5;
    const char* retry_env = std::getenv("CAMERA_RETRY_INTERVAL");
    if (retry_env) {
        retry_seconds = std::atoi(retry_env);
        if (retry_seconds < 1) retry_seconds = 1;
    }
    g_logger->info("Camera connection retry interval: " + std::to_string(retry_seconds) + " seconds");

    // Create camera driver (initially unconnected)
    auto camera_driver = std::make_shared<CameraDriver>(
        "169.254.52.101",  // Camera IP
        "admin",           // Username
        "Asdfgh918273"     // Password
    );

    // Determine if we should capture to disk
    bool preview_only_mode = false;
    const char* preview_env = std::getenv("FLIR_PREVIEW_ONLY");
    if (preview_env != nullptr && std::string(preview_env) == "1") {
      preview_only_mode = true;
      g_logger->info("Preview-only mode enabled: frames will only be streamed via the web server and not saved to disk.");
    }

    // Prepare DataHandler pointer (initially null)
    std::shared_ptr<DataHandler> data_handler;

    // Start web server immediately
    g_logger->info("Starting web server...");
    boost::asio::io_service io_service;

    // Pass null data_handler initially
    WebServer web_server(io_service, 8080, camera_driver, data_handler);
    if (!web_server.start()) {
      g_logger->error("Failed to start web server");
      return 1;
    }

    // Run IO service in a separate thread
    std::thread io_thread([&io_service]() {
      io_service.run();
    });

    g_logger->info("Web server started. Waiting for camera connection...");
    g_logger->info("Web server available at http://localhost:8080");

    int frame_count = 0;
    auto last_retry_time = std::chrono::steady_clock::now() - std::chrono::seconds(retry_seconds);

    // Main loop
    while (!g_shutdown_requested) {
      
      // Connection Logic
      if (!camera_driver->is_capturing()) {
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::seconds>(now - last_retry_time).count() >= retry_seconds) {
            last_retry_time = now;
            
            g_logger->info("Attempting to connect to camera...");
            
            bool connected = false;
            if (camera_driver->initialize()) {
                if (camera_driver->start_capture()) {
                    connected = true;
                    g_logger->info("Camera connected and capturing started.");
                } else {
                    g_logger->error("Initialized but failed to start capture.");
                }
            }

            if (connected) {
                // Initialize DataHandler if not in preview mode
                if (!preview_only_mode) {
                    g_logger->info("Initializing data handler...");

                    std::string write_path = "/media/imsel/4TBSSD/Data/";
                    const char* write_dir_env = std::getenv("WRITE_DIR");
                    if (write_dir_env != nullptr) {
                        write_path = std::string(write_dir_env);
                    }

                    // Create new instance for new session
                    data_handler = std::make_shared<DataHandler>("flir_capture", write_path);
                    data_handler->set_save_fps(save_fps);

                    // Configure thread counts
                    int rgb_threads = 4;
                    int thermal_threads = 4;
                    const char* rgb_threads_env = std::getenv("RGB_WORKER_THREADS");
                    const char* thermal_threads_env = std::getenv("THERMAL_WORKER_THREADS");
                    
                    if (rgb_threads_env) rgb_threads = std::atoi(rgb_threads_env);
                    if (thermal_threads_env) thermal_threads = std::atoi(thermal_threads_env);
                    
                    data_handler->set_thread_counts(rgb_threads, thermal_threads);

                    std::vector<StorageFormat> formats = {
                        StorageFormat::H5,
                        StorageFormat::PNG,
                        StorageFormat::JPG,
                        StorageFormat::RAW
                    };

                    // Use resolutions from camera if available, else default
                    // Note: CameraDriver logs resolution but doesn't expose it easily via public API except logs.
                    // We'll stick to default 640x480 for MP4 hint (not used currently) or assume driver handles it.
                    if (!data_handler->initialize(formats, 640, 480)) {
                        g_logger->error("Failed to initialize data handler");
                        camera_driver->stop_capture();
                        connected = false;
                        data_handler.reset();
                    } else {
                        // Update WebServer with new DataHandler
                        web_server.set_data_handler(data_handler);
                    }
                }
            }

            if (!connected) {
                // Cleanup if failed
                camera_driver->shutdown();
                // Log handled by initialize/start_capture or here
                g_logger->warning("Connection attempt failed. Retrying in " + std::to_string(retry_seconds) + " seconds.");
            }
        }
      }

      // Processing Logic (only if capturing)
      if (camera_driver->is_capturing()) {
          auto process_frame_for_mode = [&](const CameraFrame& frame) -> bool {
            if (frame.data.empty()) {
              return false;
            }
            if (data_handler) {
              return data_handler->process_frame(frame);
            }
            return true;
          };

          // Try to get frames
          auto rgb_frame = camera_driver->try_get_rgb_frame();
          auto thermal_frame = camera_driver->try_get_thermal_frame();

          if (process_frame_for_mode(rgb_frame)) {
            frame_count++;
          }

          if (process_frame_for_mode(thermal_frame)) {
            frame_count++;
          }

          // Log statistics every 100 frames
          if (frame_count % 100 == 0 && frame_count > 0) {
            std::string stats_str = "Processed " + std::to_string(frame_count) + " frames";
            if (data_handler) {
              auto stats = data_handler->get_statistics();
              for (const auto& [format, count] : stats) {
                stats_str += " | " + format + ": " + std::to_string(count);
              }
            } else {
              stats_str += " (preview-only mode)";
            }
            g_logger->info(stats_str);
            
            // Avoid spamming log if we process fast
            if (frame_count % 1000 == 0) {
                // extra check or log
            }
            
            // Reset counter to avoid overflow eventually? No, int is large enough for days.
            // But to keep "every 100 frames" accurate relative to loop, we reset logic:
            // Actually `frame_count % 100 == 0` triggers ONCE for each 100th frame.
            // But since we process 2 frames potentially, we might jump from 99 to 101?
            // Unlikely with single thread loop, but possible if we process both.
            // Let's just leave it, it's roughly correct.
          }
      } else {
          // Not capturing, sleep a bit to save CPU
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }

      // Small sleep to avoid busy-waiting
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Shutdown
    g_logger->info("Shutting down system...");

    web_server.stop();
    io_service.stop();
    io_thread.join();

    if (data_handler) {
      data_handler->shutdown();
    }
    camera_driver->stop_capture();

    if (data_handler) {
      auto final_stats = data_handler->get_statistics();
      g_logger->info("Final statistics:");
      for (const auto& [format, count] : final_stats) {
        g_logger->info(format + ": " + std::to_string(count) + " frames");
      }
    } else {
      g_logger->info("Processed " + std::to_string(frame_count) + " frames (preview-only mode)");
    }

    g_logger->info("System shutdown complete");
    return 0;

  } catch (const std::exception& e) {
    if (g_logger) {
      g_logger->critical("Exception: " + std::string(e.what()));
    } else {
      std::cerr << "Exception: " << e.what() << std::endl;
    }
    return 1;
  }
}
