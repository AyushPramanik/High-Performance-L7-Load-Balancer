#pragma once
#include "loadbalancer/config/config.hpp"
#include <boost/asio/io_context.hpp>
#include <memory>

namespace lb {
class HttpServer {
  public:
    HttpServer(boost::asio::io_context& io, Config config);
    ~HttpServer();
    void start();
    void stop();

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace lb
