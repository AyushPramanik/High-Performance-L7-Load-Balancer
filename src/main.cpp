#include "loadbalancer/server/http_server.hpp"
#include <boost/asio.hpp>
#include <csignal>
#include <iostream>
#include <spdlog/spdlog.h>
#include <thread>

int main(int argc, char** argv) {
    try {
        if (argc < 2 || argc > 3) {
            std::cerr << "usage: loadbalancer CONFIG [--validate-config]\n";

            return 2;
        }
        auto config = lb::Config::load(argv[1]);

        if (argc == 3) {
            if (std::string(argv[2]) != "--validate-config") {
                return 2;
            }

            return 0;
        }
        boost::asio::io_context io(static_cast<int>(config.workers));
        lb::HttpServer server(io, config);
        boost::asio::signal_set signals(io, SIGINT, SIGTERM);
        signals.async_wait([&](auto ec, int) {
            if (!ec) {
                spdlog::info("event=shutdown");
                server.stop();
            }
        });
        server.start();
        spdlog::info("event=listening address={} port={} workers={}", config.address, config.port,
                     config.workers);
        std::vector<std::jthread> threads;

        for (unsigned i = 1; i < config.workers; ++i) {
            threads.emplace_back([&] { io.run(); });
        }
        io.run();

        return 0;
    } catch (const std::exception& e) {
        spdlog::error("event=fatal detail={}", e.what());

        return 1;
    }
}
