#pragma once
#include "loadbalancer/backend/backend_pool.hpp"
#include <string_view>

namespace lb {
class Balancer {
  public:
    virtual ~Balancer() = default;
    virtual BackendPtr select(std::string_view key = {}) = 0;
};

class RoundRobin final : public Balancer {
  public:
    explicit RoundRobin(const BackendPool& pool) : pool_(pool) {}

    BackendPtr select(std::string_view key = {}) override;

  private:
    const BackendPool& pool_;
    std::atomic<unsigned long long> cursor_{0};
};

std::unique_ptr<Balancer> make_balancer(const std::string& algorithm, const BackendPool& pool);
} // namespace lb
