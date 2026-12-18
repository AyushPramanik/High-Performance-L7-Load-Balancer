#include "loadbalancer/balancer/balancer.hpp"
#include <gtest/gtest.h>
#include <thread>
using namespace lb;

TEST(RoundRobin, FairnessAndHealth) {
    BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 1}});
    RoundRobin rr(p);

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rr.select()->config.id, i % 2 ? "b" : "a");
    }
    p.backends()[0]->healthy = false;

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(rr.select()->config.id, "b");
    }
    p.backends()[1]->healthy = false;
    EXPECT_EQ(rr.select(), nullptr);
    p.backends()[0]->healthy = true;
    EXPECT_EQ(rr.select()->config.id, "a");
}

TEST(RoundRobin, ConcurrentFairness) {
    BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 1}});
    RoundRobin rr(p);
    std::vector<std::jthread> threads;

    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < 10000; ++j) {
                rr.select()->completed.fetch_add(1);
            }
        });
    }
    threads.clear();
    EXPECT_EQ(p.backends()[0]->completed, 40000);
    EXPECT_EQ(p.backends()[1]->completed, 40000);
}

TEST(RoundRobin, Empty) {
    BackendPool p({});
    RoundRobin r(p);
    EXPECT_EQ(r.select(), nullptr);
}

TEST(Config, RejectInvalidBounds) {
    Config c;
    EXPECT_THROW(c.validate(), std::invalid_argument);
    c.backends = {{"a", "127.0.0.1", 80, 1}};
    EXPECT_NO_THROW(c.validate());
    c.workers = 0;
    EXPECT_THROW(c.validate(), std::invalid_argument);
    c.workers = 2;
    c.backends.push_back(c.backends.front());
    EXPECT_THROW(c.validate(), std::invalid_argument);
}

TEST(Policies, WeightedDistribution) {
    BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 3}});
    auto b = make_balancer("weighted_round_robin", p);
    unsigned a = 0;

    for (int i = 0; i < 400; ++i) {
        if (b->select()->config.id == "a") {
            ++a;
        }
    }
    EXPECT_EQ(a, 100U);
}

TEST(Policies, HealthAndConcurrency) {
    for (auto name :
         {"weighted_round_robin", "least_requests", "p2c", "consistent_hash", "adaptive"}) {
        BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 2}});
        auto b = make_balancer(name, p);
        p.backends()[0]->healthy = false;
        std::atomic<unsigned> errors{0};
        std::vector<std::jthread> ts;

        for (int i = 0; i < 4; ++i) {
            ts.emplace_back([&] {
                for (int j = 0; j < 1000; ++j) {
                    if (b->select("key") != p.backends()[1]) {
                        ++errors;
                    }
                }
            });
        }
        ts.clear();
        EXPECT_EQ(errors.load(), 0U);
        p.backends()[1]->healthy = false;
        EXPECT_EQ(b->select(), nullptr);
    }
}

TEST(Policies, LeastAndAdaptive) {
    BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 1}});
    p.backends()[0]->active_requests = 10;
    EXPECT_EQ(make_balancer("least_requests", p)->select()->config.id, "b");
    p.backends()[0]->active_requests = 0;
    p.backends()[0]->latency_ms = 100;
    EXPECT_EQ(make_balancer("adaptive", p)->select()->config.id, "b");
}

TEST(Policies, HashAffinityAndFailover) {
    BackendPool p({{"a", "127.0.0.1", 80, 1}, {"b", "127.0.0.1", 81, 1}});
    auto b = make_balancer("consistent_hash", p);
    auto selected = b->select("/customer/42");

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(b->select("/customer/42"), selected);
    }
    selected->healthy = false;
    EXPECT_NE(b->select("/customer/42"), selected);
    selected->healthy = true;
    EXPECT_EQ(b->select("/customer/42"), selected);
}
