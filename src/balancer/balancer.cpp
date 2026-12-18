#include "loadbalancer/balancer/balancer.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace lb {
BackendPtr RoundRobin::select(std::string_view) {
    const auto& bs = pool_.backends();

    if (bs.empty()) {
        return {};
    }
    auto start = cursor_.fetch_add(1, std::memory_order_relaxed) % bs.size();

    for (std::size_t i = 0; i < bs.size(); ++i) {
        auto b = bs[(start + i) % bs.size()];

        if (b->healthy.load(std::memory_order_relaxed)) {
            return b;
        }
    }

    return {};
}

namespace {
// Stable FNV-1a: ring ownership does not depend on std::hash implementation.
std::uint64_t hash(std::string_view key) {
    std::uint64_t h = 14695981039346656037ULL;

    for (char c : key) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ULL;
    }

    return h;
}

class Policy final : public Balancer {
    const BackendPool& pool_;
    const std::string algorithm_;
    std::atomic<std::uint64_t> cursor_{0};
    std::vector<BackendPtr> weighted_;
    std::vector<std::pair<std::uint64_t, BackendPtr>> ring_;

  public:
    Policy(const BackendPool& p, std::string a) : pool_(p), algorithm_(std::move(a)) {
        for (auto& b : p.backends()) {
            for (unsigned i = 0; i < b->config.weight; ++i) {
                weighted_.push_back(b);
            }

            for (unsigned i = 0; i < 128; ++i) {
                ring_.emplace_back(hash(b->config.id + ":" + std::to_string(i)), b);
            }
        }
        std::sort(ring_.begin(), ring_.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    BackendPtr select(std::string_view key) override {
        const auto& bs = pool_.backends();

        if (bs.empty()) {
            return {};
        }
        auto tick = cursor_.fetch_add(1, std::memory_order_relaxed);

        if (algorithm_ == "weighted_round_robin") {
            for (std::size_t i = 0; i < weighted_.size(); ++i) {
                auto b = weighted_[(tick + i) % weighted_.size()];

                if (b->healthy.load()) {
                    return b;
                }
            }

            return {};
        }

        if (algorithm_ == "consistent_hash") {
            auto it =
                std::lower_bound(ring_.begin(), ring_.end(), hash(key),
                                 [](const auto& node, std::uint64_t h) { return node.first < h; });
            auto start = static_cast<std::size_t>(it - ring_.begin());

            for (std::size_t i = 0; i < ring_.size(); ++i) {
                auto b = ring_[(start + i) % ring_.size()].second;

                if (b->healthy.load()) {
                    return b;
                }
            }

            return {};
        }
        // SplitMix64 provides reproducible, independent sample indices without a shared RNG lock.
        auto random = [](std::uint64_t x) {
            x += 0x9e3779b97f4a7c15ULL;
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;

            return x ^ (x >> 31);
        };

        if (algorithm_ == "p2c") {
            BackendPtr a, b;
            auto start = random(tick) % bs.size();

            for (std::size_t i = 0; i < bs.size(); ++i) {
                auto candidate = bs[(start + i) % bs.size()];

                if (candidate->healthy.load()) {
                    a = candidate;
                    break;
                }
            }

            if (!a) {
                return {};
            }
            start = random(tick + 0x123456789ULL) % bs.size();

            for (std::size_t i = 0; i < bs.size(); ++i) {
                auto candidate = bs[(start + i) % bs.size()];

                if (candidate != a && candidate->healthy.load()) {
                    b = candidate;
                    break;
                }
            }

            return !b || a->active_requests.load() <= b->active_requests.load() ? a : b;
        }
        BackendPtr best;
        double best_score = std::numeric_limits<double>::max();

        for (std::size_t i = 0; i < bs.size(); ++i) {
            auto b = bs[(tick + i) % bs.size()];

            if (!b->healthy.load()) {
                continue;
            }
            double score = static_cast<double>(b->active_requests.load());

            if (algorithm_ == "adaptive") {
                score = (score + 1.0) * b->latency_ms.load() / b->config.weight;
            }

            if (score < best_score) {
                best = b;
                best_score = score;
            }
        }

        return best;
    }
};
} // namespace

std::unique_ptr<Balancer> make_balancer(const std::string& algorithm, const BackendPool& pool) {
    if (algorithm == "round_robin") {
        return std::make_unique<RoundRobin>(pool);
    }

    if (algorithm == "weighted_round_robin" || algorithm == "least_requests" ||
        algorithm == "p2c" || algorithm == "consistent_hash" || algorithm == "adaptive") {
        return std::make_unique<Policy>(pool, algorithm);
    }
    throw std::invalid_argument("unknown algorithm: " + algorithm);
}
} // namespace lb
