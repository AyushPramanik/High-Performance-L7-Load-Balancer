#pragma once
#include "loadbalancer/config/config.hpp"
#include <atomic>
#include <memory>

namespace lb {
struct Backend {
    explicit Backend(BackendConfig c) : config(std::move(c)) {}

    const BackendConfig config;
    std::atomic<bool> healthy{true};
    std::atomic<unsigned> active_requests{0}, active_connections{0};
    std::atomic<unsigned long long> completed{0}, succeeded{0}, failed{0};
    std::atomic<double> latency_ms{1.0};
};

using BackendPtr = std::shared_ptr<Backend>;
} // namespace lb
