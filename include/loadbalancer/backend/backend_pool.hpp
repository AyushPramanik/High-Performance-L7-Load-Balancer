#pragma once
#include "loadbalancer/backend/backend.hpp"

namespace lb {
class BackendPool {
  public:
    explicit BackendPool(const std::vector<BackendConfig>& configs) {
        for (const auto& c : configs) {
            backends_.push_back(std::make_shared<Backend>(c));
        }
    }

    const std::vector<BackendPtr>& backends() const noexcept {
        return backends_;
    }

  private:
    std::vector<BackendPtr> backends_;
};
} // namespace lb
