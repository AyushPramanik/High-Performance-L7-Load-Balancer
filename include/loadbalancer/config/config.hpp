#pragma once
#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

namespace lb {
struct BackendConfig {
    std::string id, address;
    unsigned short port{0};
    unsigned weight{1};
};

struct Config {
    std::string address{"127.0.0.1"}, algorithm{"round_robin"};
    unsigned short port{8080}, metrics_port{9091};
    unsigned workers{4}, max_connections{4096}, max_backend_connections{128};
    std::size_t body_limit{1024 * 1024};
    unsigned header_limit{16384};
    std::chrono::milliseconds timeout{5000}, health_interval{2000}, shutdown_timeout{10000};
    unsigned failure_threshold{3}, recovery_threshold{2};
    std::vector<BackendConfig> backends;
    static Config load(const std::string& path);
    void validate() const;
};
} // namespace lb
