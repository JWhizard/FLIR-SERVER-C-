#pragma once

#include <string>
#include <memory>
#include <thread>
#include <mutex>
#include <map>
#include <functional>
#include <boost/asio.hpp>
#include <boost/enable_shared_from_this.hpp>
#include <boost/shared_ptr.hpp>
#include <boost/bind/bind.hpp>
#include <boost/beast/http.hpp>
#include "../camera_driver/camera_driver.h"
#include "../data_handler/data_handler.h"
#include "../utils/logger.h"
#include "../utils/system_monitor.h"

namespace flir {

class HttpSession;

/**
 * @struct HttpRequest
 * Represents an HTTP request
 */
struct HttpRequest {
  std::string method;           // GET, POST, etc.
  std::string path;             // URL path
  std::string query_string;     // Query parameters
  std::map<std::string, std::string> headers;
  std::string body;
};

/**
 * @struct HttpResponse
 * Represents an HTTP response
 */
struct HttpResponse {
  int status_code;
  std::string content_type;
  std::string body;
  std::map<std::string, std::string> headers;

  HttpResponse(int code = 200, const std::string& type = "text/plain")
      : status_code(code), content_type(type) {}
};

/**
 * @typedef RouteHandler
 * Function type for handling HTTP requests
 */
using RouteHandler = std::function<HttpResponse(const HttpRequest&)>;

/**
 * @class WebServer
 * Boost.ASIO-based HTTP server for FLIR camera system
 */
class WebServer {
 public:
  /**
   * @brief Constructor
   * @param io_service Boost ASIO IO service
   * @param port Port to listen on
   * @param camera_driver Shared camera driver instance
   * @param data_handler Shared data handler instance
   */
  WebServer(boost::asio::io_service& io_service,
            unsigned short port,
            std::shared_ptr<CameraDriver> camera_driver,
            std::shared_ptr<DataHandler> data_handler);

  /**
   * @brief Start the web server
   * @return true if successful
   */
  bool start();

  /**
   * @brief Stop the web server
   */
  void stop();

  /**
   * @brief Register a route handler
   * @param path URL path pattern
   * @param method HTTP method (GET, POST, etc.)
   * @param handler Handler function
   */
  void register_route(const std::string& path,
                      const std::string& method,
                      RouteHandler handler);

  /**
   * @brief Update the data handler instance
   * @param data_handler Shared pointer to data handler
   */
  void set_data_handler(std::shared_ptr<DataHandler> data_handler) {
    data_handler_ = std::move(data_handler);
  }

  /**
   * @brief Check if server is running
   */
  bool is_running() const { return running_; }
  unsigned short port() const { return actual_port_; }

 private:
  // ASIO components
  boost::asio::io_service& io_service_;
  std::unique_ptr<boost::asio::ip::tcp::acceptor> acceptor_;
  unsigned short port_;
  unsigned short actual_port_;
  std::atomic<bool> running_;

  // Dependencies
  std::shared_ptr<CameraDriver> camera_driver_;
  std::shared_ptr<DataHandler> data_handler_;
  std::shared_ptr<SystemMonitor> system_monitor_;

  // Routes
  std::map<std::pair<std::string, std::string>, RouteHandler> routes_;

  // Logger
  std::shared_ptr<Logger> logger_;
  std::string static_root_;

  // Connection handling
  class Connection : public boost::enable_shared_from_this<Connection> {
   public:
    typedef boost::shared_ptr<Connection> pointer;

    static pointer create(boost::asio::io_service& io_service,
                          WebServer* server) {
      return pointer(new Connection(io_service, server));
    }

    boost::asio::ip::tcp::socket& socket() { return socket_; }

    void start();

   private:
    boost::asio::ip::tcp::socket socket_;
    WebServer* server_;
    enum { max_length = 8192 };
    char data_[max_length];

    Connection(boost::asio::io_service& io_service, WebServer* server)
        : socket_(io_service), server_(server) {}

    void handle_read(const boost::system::error_code& error,
                     size_t bytes_transferred);
    void handle_write(const boost::system::error_code& error);
  };

  void start_accept();
  void handle_accept(Connection::pointer new_connection,
                     const boost::system::error_code& error);
  HttpResponse serve_static(const std::string& path);
  HttpResponse dispatch_route(const HttpRequest& req);
  HttpRequest convert_request(const boost::beast::http::request<boost::beast::http::string_body>& req);
  boost::beast::http::response<boost::beast::http::string_body> build_response(
      const boost::beast::http::request<boost::beast::http::string_body>& req);

  friend class HttpSession;
};

}  // namespace flir
