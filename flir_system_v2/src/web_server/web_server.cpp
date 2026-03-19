#include "web_server.h"

#include <boost/asio/dispatch.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <opencv2/imgcodecs.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace beast = boost::beast;          // from <boost/beast.hpp>
namespace http = beast::http;            // from <boost/beast/http.hpp>
namespace net = boost::asio;             // from <boost/asio.hpp>
using tcp = net::ip::tcp;                // from <boost/asio/ip/tcp.hpp>

namespace flir {

namespace {

std::string detect_mime_type(const std::string& path) {
  auto ext_pos = path.find_last_of('.');
  if (ext_pos == std::string::npos) return "text/plain";
  std::string ext = path.substr(ext_pos + 1);
  if (ext == "htm" || ext == "html") return "text/html";
  if (ext == "css") return "text/css";
  if (ext == "js") return "application/javascript";
  if (ext == "json") return "application/json";
  if (ext == "png") return "image/png";
  if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
  if (ext == "svg") return "image/svg+xml";
  return "application/octet-stream";
}

bool path_has_parent_ref(const std::string& path) {
  return path.find("..") != std::string::npos;
}

}  // namespace

// Forward declaration
class HttpSession;

WebServer::WebServer(boost::asio::io_service& io_service,
                     unsigned short port,
                     std::shared_ptr<CameraDriver> camera_driver,
                     std::shared_ptr<DataHandler> data_handler)
    : io_service_(io_service),
      acceptor_(nullptr),
      port_(port),
      actual_port_(port),
      running_(false),
      camera_driver_(std::move(camera_driver)),
      data_handler_(std::move(data_handler)),
      system_monitor_(std::make_shared<SystemMonitor>()),
      logger_(std::make_shared<Logger>("WebServer")) {
  // Choose a static root that works both from build/ and source/ trees
  std::vector<std::filesystem::path> candidates = {
      std::filesystem::current_path() / "static",
      std::filesystem::current_path() / "web_static",
      std::filesystem::current_path() / "src" / "web_server" / "static",
      std::filesystem::path("/home/imsel/new_script/flir_system_v2/src/web_server/static")};

  for (const auto& candidate : candidates) {
    std::error_code ec;
    if (std::filesystem::exists(candidate, ec)) {
      static_root_ = candidate.string();
      break;
    }
  }

  if (static_root_.empty()) {
    static_root_ = (std::filesystem::current_path() / "static").string();
  }
}

bool WebServer::start() {
  try {
    tcp::endpoint endpoint(tcp::v4(), port_);

    acceptor_ = std::make_unique<tcp::acceptor>(io_service_);
    acceptor_->open(endpoint.protocol());
    acceptor_->set_option(tcp::acceptor::reuse_address(true));
    acceptor_->bind(endpoint);
    acceptor_->listen();

    actual_port_ = acceptor_->local_endpoint().port();

    running_ = true;
    logger_->info("Web server started on port " + std::to_string(actual_port_));
    logger_->info("Serving static files from: " + static_root_);

    // Register default routes (JSON)
    register_route("/api/health", "GET", [this](const HttpRequest&) {
      HttpResponse resp(200, "application/json");
      resp.body = R"({"status":"ok"})";
      resp.headers["Cache-Control"] = "no-store";
      return resp;
    });

            register_route("/api/status", "GET", [this](const HttpRequest&) {

              HttpResponse resp(200, "application/json");

              std::ostringstream oss;

              oss << "{";

              oss << "\"running\":true";

              

              bool connected = camera_driver_ && camera_driver_->is_capturing();

              oss << ",\"connected\":" << (connected ? "true" : "false");

        

              if (data_handler_) {

                oss << ",\"recording\":" << (data_handler_->is_recording() ? "true" : "false");

                auto stats = data_handler_->get_statistics();

                oss << ",\"output_dir\":\"" << data_handler_->get_output_dir() << "\"";
                oss << ",\"base_path\":\"" << data_handler_->get_base_path() << "\"";

                oss << ",\"bytes_written\":" << data_handler_->get_bytes_written();

                oss << ",\"formats\":{";

                bool first = true;

                for (const auto& kv : stats) {

                  if (!first) oss << ",";

                  first = false;

                  oss << "\"" << kv.first << "\":" << kv.second;

                }

                oss << "}";

              }

        

              if (camera_driver_) {

                oss << ",\"queues\":{\"rgb\":" << camera_driver_->get_rgb_queue_size()

                    << ",\"thermal\":" << camera_driver_->get_thermal_queue_size() << "}";

              }

        

              if (system_monitor_) {

                auto s = system_monitor_->get_stats();

                oss << ",\"system\":{";

                oss << "\"cpu_usage_percent\":" << s.cpu_usage_percent << ",";

                oss << "\"core_usages\":[";

                for (size_t i = 0; i < s.core_usages.size(); ++i) {

                  oss << "{\"core_id\":" << s.core_usages[i].core_id << ",\"usage\":" << s.core_usages[i].usage_percent << "}";

                  if (i < s.core_usages.size() - 1) oss << ",";

                }

                oss << "],";

                oss << "\"ram\":{\"used_mb\":" << s.ram_used_mb << ",\"total_mb\":" << s.ram_total_mb << ",\"percent\":" << s.ram_usage_percent << "},";

                oss << "\"swap\":{\"used_mb\":" << s.swap_used_mb << ",\"total_mb\":" << s.swap_total_mb << ",\"percent\":" << s.swap_usage_percent << "},";

                oss << "\"temperatures\":{\"cpu\":" << s.cpu_temperature_celsius << ",\"extra\":[";

                for (size_t i = 0; i < s.extra_temperatures.size(); ++i) {

                  oss << s.extra_temperatures[i];

                  if (i < s.extra_temperatures.size() - 1) oss << ",";

                }

                oss << "]},";

                oss << "\"disks\":{";

                oss << "\"data\":{\"used_gb\":" << s.disk_used_gb << ",\"total_gb\":" << s.disk_total_gb << ",\"percent\":" << s.disk_usage_percent << "},";

                oss << "\"root\":{\"used_gb\":" << s.root_used_gb << ",\"total_gb\":" << s.root_total_gb << ",\"percent\":" << s.root_usage_percent << "}";

                oss << "},";

                oss << "\"disk_io\":[";

                for (size_t i = 0; i < s.disk_io_stats.size(); ++i) {

                  oss << "{\"device\":\"" << s.disk_io_stats[i].device << "\",\"read_bps\":" << s.disk_io_stats[i].read_speed_bps << ",\"write_bps\":" << s.disk_io_stats[i].write_speed_bps << "}";

                  if (i < s.disk_io_stats.size() - 1) oss << ",";

                }

                oss << "],";

                oss << "\"network\":[";

                for (size_t i = 0; i < s.network_stats.size(); ++i) {

                  oss << "{\"interface\":\"" << s.network_stats[i].interface << "\",\"rx_bps\":" << s.network_stats[i].rx_speed_bps << ",\"tx_bps\":" << s.network_stats[i].tx_speed_bps << "}";

                  if (i < s.network_stats.size() - 1) oss << ",";

                }

                oss << "],";

                oss << "\"uptime\":" << s.uptime_seconds;

                oss << "}";

              }

        

              oss << "}";

              resp.body = oss.str();

              resp.headers["Cache-Control"] = "no-store";

              return resp;

            });

        

            register_route("/api/recording/start", "POST", [this](const HttpRequest&) {

              HttpResponse resp(200, "application/json");

              if (!data_handler_) {

                resp.status_code = 503;

                resp.body = R"({"error":"data handler unavailable"})";

                return resp;

              }

        

              if (data_handler_->start_recording()) {

                resp.body = R"({"status":"ok", "message":"recording started"})";

              } else {

                resp.status_code = 500;

                resp.body = R"({"error":"failed to start recording"})";

              }

              return resp;

            });

        

            register_route("/api/recording/stop", "POST", [this](const HttpRequest&) {

              HttpResponse resp(200, "application/json");

              if (!data_handler_) {

                resp.status_code = 503;

                resp.body = R"({"error":"data handler unavailable"})";

                return resp;

              }

        

              data_handler_->stop_recording();

              resp.body = R"({"status":"ok", "message":"recording stopped"})";

              return resp;

            });

            register_route("/api/recording/directory", "POST", [this](const HttpRequest& req) {
              HttpResponse resp(200, "application/json");
              if (!data_handler_) {
                resp.status_code = 503;
                resp.body = R"({"error":"data handler unavailable"})";
                return resp;
              }

              std::string new_path = req.body;
              // Simple JSON parsing for {"path": "..."} or plain string if not json
              // Assuming plain string or simple json parsing
              size_t path_pos = new_path.find("\"path\":");
              if (path_pos != std::string::npos) {
                 size_t start_quote = new_path.find("\"", path_pos + 7);
                 size_t end_quote = new_path.find("\"", start_quote + 1);
                 if (start_quote != std::string::npos && end_quote != std::string::npos) {
                     new_path = new_path.substr(start_quote + 1, end_quote - start_quote - 1);
                 }
              }
              
              // Trim whitespace/newlines
              new_path.erase(0, new_path.find_first_not_of(" \n\r\t\""));
              new_path.erase(new_path.find_last_not_of(" \n\r\t\"") + 1);

              if (new_path.empty()) {
                  resp.status_code = 400;
                  resp.body = R"({"error":"empty path"})";
                  return resp;
              }

              if (data_handler_->is_recording()) {
                  resp.status_code = 409; // Conflict
                  resp.body = R"({"error":"cannot change path while recording"})";
                  return resp;
              }

              data_handler_->set_base_path(new_path);
              resp.body = R"({"status":"ok", "message":"base path updated"})";
              return resp;
            });
        

    register_route("/api/frame/rgb", "GET", [this](const HttpRequest&) {
      HttpResponse resp;
      if (!camera_driver_) {
        resp.status_code = 503;
        resp.content_type = "application/json";
        resp.body = R"({"error":"camera unavailable"})";
        return resp;
      }
      auto frame = camera_driver_->get_latest_rgb_frame();
      if (frame.data.empty()) {
        resp.status_code = 503;
        resp.content_type = "application/json";
        resp.body = R"({"error":"no rgb frame"})";
        return resp;
      }
      std::vector<uchar> jpeg;
      if (!cv::imencode(".jpg", frame.data, jpeg)) {
        resp.status_code = 500;
        resp.content_type = "application/json";
        resp.body = R"({"error":"encode failed"})";
        return resp;
      }
      resp.status_code = 200;
      resp.content_type = "image/jpeg";
      resp.body.assign(reinterpret_cast<char*>(jpeg.data()), jpeg.size());
      resp.headers["Cache-Control"] = "no-store";
      return resp;
    });

    register_route("/api/frame/thermal", "GET", [this](const HttpRequest&) {
      HttpResponse resp;
      if (!camera_driver_) {
        resp.status_code = 503;
        resp.content_type = "application/json";
        resp.body = R"({"error":"camera unavailable"})";
        return resp;
      }
      auto frame = camera_driver_->get_latest_thermal_frame();
      if (frame.data.empty()) {
        resp.status_code = 503;
        resp.content_type = "application/json";
        resp.body = R"({"error":"no thermal frame"})";
        return resp;
      }
      std::vector<uchar> jpeg;
      if (!cv::imencode(".jpg", frame.data, jpeg)) {
        resp.status_code = 500;
        resp.content_type = "application/json";
        resp.body = R"({"error":"encode failed"})";
        return resp;
      }
      resp.status_code = 200;
      resp.content_type = "image/jpeg";
      resp.body.assign(reinterpret_cast<char*>(jpeg.data()), jpeg.size());
      resp.headers["Cache-Control"] = "no-store";
      return resp;
    });

    // GET endpoint to read current PTZ values
    register_route("/api/ptz", "GET", [this](const HttpRequest&) {
      HttpResponse resp(200, "application/json");
      if (!camera_driver_) {
        resp.status_code = 503;
        resp.body = R"({"error":"camera unavailable"})";
        return resp;
      }

      const PTZStateSnapshot snapshot = camera_driver_->get_ptz_snapshot(true);

      std::ostringstream oss;
      oss << "{\"pan\":" << snapshot.pan_degrees
          << ",\"tilt\":" << snapshot.tilt_degrees
          << ",\"zoom\":" << snapshot.zoom_magnification
          << ",\"source\":\"" << (snapshot.source == PTZSource::HARDWARE ? "HARDWARE" : "ESTIMATED") << "\""
          << "}";
      resp.body = oss.str();
      return resp;
    });

    register_route("/api/ptz", "POST", [this](const HttpRequest& req) {
      HttpResponse resp(200, "application/json");
      if (!camera_driver_) {
        resp.status_code = 503;
        resp.body = R"({"error":"camera unavailable"})";
        return resp;
      }

      std::string body = req.body;
      bool success = false;

      // New: Variable speed joystick control
      if (body.rfind("move:", 0) == 0) {
        std::string values = body.substr(5);
        size_t comma_pos = values.find(',');
        if (comma_pos != std::string::npos) {
          try {
            float pan_delta = std::stof(values.substr(0, comma_pos));
            float tilt_delta = std::stof(values.substr(comma_pos + 1));
            success = camera_driver_->move_pan_tilt(pan_delta, tilt_delta);
          } catch (...) {
            // Error parsing floats, success remains false
          }
        }
      } 
      // New: Continuous zoom control
      else if (body.rfind("zoom:", 0) == 0) {
        try {
          float delta = std::stof(body.substr(5));
          success = camera_driver_->move_visual_zoom(delta);
        } catch (...) {}
      }
      // Absolute set commands for manual input
      else if (body.rfind("set_pan:", 0) == 0) {
        try {
          float pan = std::stof(body.substr(8));
          float current_pan, current_tilt;
          camera_driver_->get_pan_tilt(current_pan, current_tilt);
          success = camera_driver_->set_pan_tilt(pan, current_tilt);
        } catch (...) {}
      }
      else if (body.rfind("set_tilt:", 0) == 0) {
        try {
          float tilt = std::stof(body.substr(9));
          float current_pan, current_tilt;
          camera_driver_->get_pan_tilt(current_pan, current_tilt);
          success = camera_driver_->set_pan_tilt(current_pan, tilt);
        } catch (...) {}
      }
      else if (body.rfind("set_zoom:", 0) == 0) {
        try {
          float zoom = std::stof(body.substr(9));
          success = camera_driver_->set_visual_zoom(zoom);
        } catch (...) {}
      }
      // Old: Zoom and keyboard step controls
      else if (body.find("zoom_in") != std::string::npos) {
        success = camera_driver_->move_visual_zoom(1.0f);
      } else if (body.find("zoom_out") != std::string::npos) {
        success = camera_driver_->move_visual_zoom(-1.0f);
      } 
      else {
        float step = 5.0f;
        size_t colon_pos = body.find(':');
        if (colon_pos != std::string::npos) {
          try { step = std::stof(body.substr(colon_pos + 1)); } catch (...) {}
        }

        float d_pan = 0, d_tilt = 0;
        if (body.find("pan_left") != std::string::npos) d_pan = -step;
        else if (body.find("pan_right") != std::string::npos) d_pan = step;
        else if (body.find("tilt_up") != std::string::npos) d_tilt = step;
        else if (body.find("tilt_down") != std::string::npos) d_tilt = -step;
        
        if (d_pan != 0 || d_tilt != 0) {
            success = camera_driver_->move_pan_tilt(d_pan, d_tilt);
        }
      }

      if (success) {
        resp.body = R"({"status":"ok"})";
      } else {
        resp.status_code = 500;
        resp.body = R"({"error":"command failed"})";
      }
      return resp;
    });

    start_accept();
    return true;
  } catch (const std::exception& e) {
    logger_->error("Failed to start web server: " + std::string(e.what()));
    running_ = false;
    return false;
  }
}

void WebServer::stop() {
  running_ = false;
  if (acceptor_) {
    acceptor_->close();
  }
  logger_->info("Web server stopped");
}

void WebServer::register_route(const std::string& path,
                              const std::string& method,
                              RouteHandler handler) {
  auto key = std::make_pair(path, method);
  routes_[key] = std::move(handler);
  logger_->debug("Route registered: " + method + " " + path);
}

// --------------------- Connection handling (Beast HTTP) --------------------

class HttpSession : public std::enable_shared_from_this<HttpSession> {
 public:
  HttpSession(tcp::socket socket, WebServer* server)
      : socket_(std::move(socket)), server_(server) {}

  void run() {
    http::async_read(socket_, buffer_, request_,
                     beast::bind_front_handler(&HttpSession::on_read,
                                               shared_from_this()));
  }

 private:
  tcp::socket socket_;
  beast::flat_buffer buffer_;
  http::request<http::string_body> request_;
  http::response<http::string_body> response_;
  WebServer* server_;

  void on_read(beast::error_code ec, std::size_t) {
    if (ec == http::error::end_of_stream) {
      return do_close();
    }
    if (ec) {
      return;
    }

    response_ = server_->build_response(request_);
    auto self = shared_from_this();
    http::async_write(socket_, response_,
                      [self](beast::error_code write_ec, std::size_t) {
                        if (write_ec) {
                          return;
                        }
                        self->do_close();
                      });
  }

  void do_close() {
    beast::error_code ec;
    socket_.shutdown(tcp::socket::shutdown_send, ec);
  }
};

void WebServer::start_accept() {
  auto socket = std::make_shared<tcp::socket>(io_service_);
  acceptor_->async_accept(*socket, [this, socket](beast::error_code ec) {
    if (!ec) {
      std::make_shared<HttpSession>(std::move(*socket), this)->run();
    }
    if (running_) {
      start_accept();
    }
  });
}

void WebServer::handle_accept(Connection::pointer, const boost::system::error_code&) {
  // Legacy path retained for header compatibility (unused with Beast implementation)
}

// --------------------- Request handling --------------------

HttpResponse WebServer::serve_static(const std::string& path) {
  HttpResponse resp;
  if (path_has_parent_ref(path)) {
    resp.status_code = 403;
    resp.content_type = "text/plain";
    resp.body = "Forbidden";
    return resp;
  }

  std::filesystem::path target = static_root_.empty()
                                     ? std::filesystem::path("static")
                                     : std::filesystem::path(static_root_);

  std::filesystem::path requested = target / path;
  if (std::filesystem::is_directory(requested)) {
    requested /= "index.html";
  }

  std::error_code ec;
  if (!std::filesystem::exists(requested, ec)) {
    resp.status_code = 404;
    resp.content_type = "text/plain";
    resp.body = "Not Found";
    return resp;
  }

  std::ifstream file(requested, std::ios::binary);
  if (!file) {
    resp.status_code = 500;
    resp.content_type = "text/plain";
    resp.body = "Failed to read file";
    return resp;
  }

  std::ostringstream buffer;
  buffer << file.rdbuf();

  resp.status_code = 200;
  resp.content_type = detect_mime_type(requested.string());
  resp.body = buffer.str();
  resp.headers["Cache-Control"] = "no-store";

  return resp;
}

HttpResponse WebServer::dispatch_route(const HttpRequest& req) {
  auto it = routes_.find(std::make_pair(req.path, req.method));
  if (it != routes_.end()) {
    try {
      return it->second(req);
    } catch (const std::exception& e) {
      HttpResponse resp(500, "application/json");
      resp.body = std::string("{\"error\":\"") + e.what() + "\"}";
      return resp;
    }
  }

  // Static handling
  if (req.method == "GET") {
    if (req.path == "/") {
      return serve_static("index.html");
    }
    if (req.path.rfind("/static/", 0) == 0) {
      return serve_static(req.path.substr(std::string("/static/").size()));
    }
    // Allow direct file requests e.g. /app.js /styles.css
    if (req.path.find('.') != std::string::npos) {
      return serve_static(req.path.substr(1));
    }
  }

  HttpResponse resp(404, "application/json");
  resp.body = R"({"error":"route not found"})";
  return resp;
}

HttpRequest WebServer::convert_request(const http::request<http::string_body>& req) {
  HttpRequest out;
  out.method = req.method_string().to_string();
  std::string target = req.target().to_string();

  auto qpos = target.find('?');
  if (qpos != std::string::npos) {
    out.path = target.substr(0, qpos);
    out.query_string = target.substr(qpos + 1);
  } else {
    out.path = target;
  }

  for (const auto& field : req) {
    out.headers.emplace(field.name_string().to_string(), field.value().to_string());
  }
  out.body = req.body();
  return out;
}

http::response<http::string_body> WebServer::build_response(
    const http::request<http::string_body>& req) {
  auto internal_req = convert_request(req);
  HttpResponse internal_resp = dispatch_route(internal_req);

  http::response<http::string_body> res;
  res.result(static_cast<http::status>(internal_resp.status_code));
  res.version(req.version());
  res.set(http::field::content_type, internal_resp.content_type);
  res.keep_alive(false);

  for (const auto& kv : internal_resp.headers) {
    res.set(kv.first, kv.second);
  }

  res.body() = std::move(internal_resp.body);
  res.prepare_payload();
  return res;
}

// Legacy methods retained for header compatibility
void WebServer::Connection::start() {}
void WebServer::Connection::handle_read(const boost::system::error_code&, size_t) {}
void WebServer::Connection::handle_write(const boost::system::error_code&) {}

}  // namespace flir
