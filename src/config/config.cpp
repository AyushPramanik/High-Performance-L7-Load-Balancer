#include "loadbalancer/config/config.hpp"
#include <boost/asio/ip/address.hpp>
#include <set>
#include <stdexcept>
#include <yaml-cpp/yaml.h>

namespace lb {
Config Config::load(const std::string& path) {
    const auto n = YAML::LoadFile(path);
    Config c;

    if (!n.IsMap()) {
        throw std::invalid_argument("configuration must be a map");
    }
    const std::set<std::string> keys{"address",
                                     "port",
                                     "metrics_port",
                                     "workers",
                                     "algorithm",
                                     "max_connections",
                                     "max_backend_connections",
                                     "body_limit",
                                     "header_limit",
                                     "timeout_ms",
                                     "health_interval_ms",
                                     "shutdown_timeout_ms",
                                     "failure_threshold",
                                     "recovery_threshold",
                                     "backends"};

    for (const auto& item : n) {
        if (!keys.contains(item.first.as<std::string>())) {
            throw std::invalid_argument("unknown configuration key: " +
                                        item.first.as<std::string>());
        }
    }
#define READ(key)                                                                                  \
    if (n[#key])                                                                                   \
    c.key = n[#key].as<decltype(c.key)>()
    READ(address);
    READ(port);
    READ(metrics_port);
    READ(workers);
    READ(algorithm);
    READ(max_connections);
    READ(max_backend_connections);
    READ(body_limit);
    READ(header_limit);
    READ(failure_threshold);
    READ(recovery_threshold);
#undef READ
    if (n["timeout_ms"]) {
        c.timeout = std::chrono::milliseconds(n["timeout_ms"].as<long long>());
    }

    if (n["health_interval_ms"]) {
        c.health_interval = std::chrono::milliseconds(n["health_interval_ms"].as<long long>());
    }

    if (n["shutdown_timeout_ms"]) {
        c.shutdown_timeout = std::chrono::milliseconds(n["shutdown_timeout_ms"].as<long long>());
    }

    if (n["backends"]) {
        for (const auto& b : n["backends"]) {
            for (const auto& kv : b) {
                auto k = kv.first.as<std::string>();

                if (k != "id" && k != "address" && k != "port" && k != "weight") {
                    throw std::invalid_argument("unknown backend key: " + k);
                }
            }
            c.backends.push_back({b["id"].as<std::string>(), b["address"].as<std::string>(),
                                  b["port"].as<unsigned short>(),
                                  b["weight"] ? b["weight"].as<unsigned>() : 1});
        }
    }
    c.validate();

    return c;
}

void Config::validate() const {
    boost::asio::ip::make_address(address);

    if (!port || !workers || workers > 256 || !max_connections || !max_backend_connections ||
        !body_limit || body_limit > 64 * 1024 * 1024 || header_limit < 1024 ||
        header_limit > 1024 * 1024 || timeout.count() <= 0 || health_interval.count() <= 0 ||
        shutdown_timeout.count() <= 0 || !failure_threshold || !recovery_threshold ||
        backends.empty()) {
        throw std::invalid_argument("invalid configuration bounds");
    }
    const std::set<std::string> policies{"round_robin", "weighted_round_robin", "least_requests",
                                         "p2c",         "consistent_hash",      "adaptive"};

    if (!policies.contains(algorithm)) {
        throw std::invalid_argument("unknown algorithm");
    }
    std::set<std::string> ids;

    for (const auto& b : backends) {
        boost::asio::ip::make_address(b.address);

        if (b.id.empty() || !ids.insert(b.id).second || !b.port || !b.weight || b.weight > 1000) {
            throw std::invalid_argument("invalid or duplicate backend");
        }
    }
}
} // namespace lb
