#include "loadbalancer/server/http_server.hpp"
#include "loadbalancer/balancer/balancer.hpp"
#include "loadbalancer/proxy/headers.hpp"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <mutex>
#include <spdlog/spdlog.h>
#include <unordered_map>

namespace lb {
namespace net = boost::asio;
namespace beast = boost::beast;
using tcp = net::ip::tcp;
using Error = boost::system::error_code;
using Response = http::response<http::string_body>;

struct HttpServer::Impl : std::enable_shared_from_this<HttpServer::Impl> {
    struct Session;
    net::io_context& io;
    const Config config;
    BackendPool pool;
    std::unique_ptr<Balancer> balancer;
    tcp::acceptor acceptor;
    net::steady_timer shutdown_timer;
    std::atomic<bool> stopping{false};
    std::mutex mutex;
    std::unordered_map<Session*, std::weak_ptr<Session>> sessions;

    Impl(net::io_context& context, Config c)
        : io(context), config(std::move(c)), pool(config.backends),
          balancer(make_balancer(config.algorithm, pool)), acceptor(net::make_strand(io)),
          shutdown_timer(acceptor.get_executor()) {
        const tcp::endpoint endpoint(net::ip::make_address(config.address), config.port);
        acceptor.open(endpoint.protocol());
        acceptor.set_option(net::socket_base::reuse_address(true));
        acceptor.bind(endpoint);
        acceptor.listen(net::socket_base::max_listen_connections);
    }

    void start();
    void stop();

    void remove(Session* s) {
        bool empty;
        {
            std::lock_guard lock(mutex);
            sessions.erase(s);
            empty = sessions.empty();
        }

        if (empty && stopping.load()) {
            net::post(acceptor.get_executor(), [self = shared_from_this()] {
                std::lock_guard lock(self->mutex);

                if (self->sessions.empty()) {
                    self->shutdown_timer.cancel();
                }
            });
        }
    }

    std::vector<std::shared_ptr<Session>> live_sessions() {
        std::vector<std::shared_ptr<Session>> result;
        std::lock_guard lock(mutex);

        for (auto& [_, weak] : sessions) {
            if (auto s = weak.lock()) {
                result.push_back(std::move(s));
            }
        }

        return result;
    }
};

struct HttpServer::Impl::Session : std::enable_shared_from_this<Session> {
    std::shared_ptr<Impl> owner;
    beast::tcp_stream client;
    std::unique_ptr<beast::tcp_stream> upstream;
    beast::flat_buffer input;
    bool reading{true}, draining{false};

    explicit Session(std::shared_ptr<Impl> p, tcp::socket socket)
        : owner(std::move(p)), client(std::move(socket)),
          input(owner->config.header_limit + owner->config.body_limit + 8192) {}

    ~Session() {
        owner->remove(this);
    }

    void close() {
        Error ec;
        client.socket().cancel(ec);
        client.socket().close(ec);

        if (upstream) {
            upstream->socket().cancel(ec);
            upstream->socket().close(ec);
        }
    }

    void drain(bool force) {
        net::dispatch(client.get_executor(), [self = shared_from_this(), force] {
            self->draining = true;

            if (force || self->reading) {
                self->close();
            }
        });
    }

    Response error(http::status status, std::string body) {
        Response r(status, 11);
        r.set(http::field::content_type, "text/plain");
        r.body() = std::move(body);
        r.keep_alive(false);
        r.prepare_payload();

        return r;
    }

    net::awaitable<void> send_error(http::status status, std::string body) {
        auto r = error(status, std::move(body));
        Error ec;
        client.expires_after(owner->config.timeout);
        co_await http::async_write(client, r, net::redirect_error(net::use_awaitable, ec));
    }

    net::awaitable<Response> forward(http::request<http::string_body>& req) {
        auto backend = owner->balancer->select(std::string(req.target()));

        if (!backend) {
            co_return error(http::status::service_unavailable, "no healthy backend\n");
        }
        backend->active_requests.fetch_add(1, std::memory_order_relaxed);
        backend->active_connections.fetch_add(1, std::memory_order_relaxed);

        struct Account {
            BackendPtr b;
            std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
            bool ok{false};

            ~Account() {
                b->active_requests--;
                b->active_connections--;
                b->completed++;

                if (ok) {
                    b->succeeded++;
                } else {
                    b->failed++;
                }
                double elapsed = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - start)
                                     .count();
                auto old = b->latency_ms.load();

                while (!b->latency_ms.compare_exchange_weak(old, old * 0.8 + elapsed * 0.2)) {
                }
            }
        } account{backend};

        upstream = std::make_unique<beast::tcp_stream>(client.get_executor());
        const auto deadline = std::chrono::steady_clock::now() + owner->config.timeout;
        upstream->expires_at(deadline);
        Error ec;
        co_await upstream->async_connect(
            tcp::endpoint(net::ip::make_address(backend->config.address), backend->config.port),
            net::redirect_error(net::use_awaitable, ec));

        if (ec) {
            co_return error(ec == beast::error::timeout ? http::status::gateway_timeout
                                                        : http::status::bad_gateway,
                            "upstream connect failed\n");
        }
        req.keep_alive(false);
        co_await http::async_write(*upstream, req, net::redirect_error(net::use_awaitable, ec));

        if (ec) {
            co_return error(ec == beast::error::timeout ? http::status::gateway_timeout
                                                        : http::status::bad_gateway,
                            "upstream write failed\n");
        }
        beast::flat_buffer buffer(owner->config.body_limit + owner->config.header_limit + 8192);

        for (unsigned interim = 0; interim < 8; ++interim) {
            http::response_parser<http::string_body> parser;
            parser.body_limit(owner->config.body_limit);
            parser.header_limit(owner->config.header_limit);
            parser.skip(req.method() == http::verb::head);
            co_await http::async_read(*upstream, buffer, parser,
                                      net::redirect_error(net::use_awaitable, ec));

            if (ec) {
                co_return error(ec == beast::error::timeout ? http::status::gateway_timeout
                                                            : http::status::bad_gateway,
                                "upstream response failed\n");
            }
            auto r = parser.release();

            if (r.result_int() == 101) {
                co_return error(http::status::bad_gateway, "upstream upgrade unsupported\n");
            }

            if (r.result_int() < 200) {
                continue;
            }

            if (!strip_hop_headers(r)) {
                co_return error(http::status::bad_gateway, "invalid upstream connection options\n");
            }

            if (req.method() != http::verb::head && r.result() != http::status::not_modified &&
                r.result() != http::status::no_content) {
                r.prepare_payload();
            }
            account.ok = r.result_int() < 500;
            upstream.reset();

            co_return r;
        }

        co_return error(http::status::bad_gateway, "too many informational responses\n");
    }

    net::awaitable<void> run() {
        try {
            while (!draining && !owner->stopping.load()) {
                reading = true;
                Error ec;
                http::request_parser<http::string_body> parser;
                parser.body_limit(owner->config.body_limit);
                parser.header_limit(owner->config.header_limit);
                client.expires_after(owner->config.timeout);
                co_await http::async_read_header(client, input, parser,
                                                 net::redirect_error(net::use_awaitable, ec));

                if (ec) {
                    if (ec != http::error::end_of_stream && ec != net::error::operation_aborted &&
                        ec != beast::error::timeout) {
                        co_await send_error(ec == http::error::body_limit
                                                ? http::status::payload_too_large
                                            : ec == http::error::header_limit
                                                ? http::status::request_header_fields_too_large
                                                : http::status::bad_request,
                                            "invalid HTTP request\n");
                    }
                    break;
                }

                if (parser.get().find(http::field::expect) != parser.get().end()) {
                    co_await send_error(http::status::expectation_failed, "Expect unsupported\n");
                    break;
                }
                co_await http::async_read(client, input, parser,
                                          net::redirect_error(net::use_awaitable, ec));

                if (ec) {
                    co_await send_error(ec == http::error::body_limit
                                            ? http::status::payload_too_large
                                            : http::status::bad_request,
                                        "invalid request body\n");
                    break;
                }
                auto req = parser.release();
                reading = false;
                const bool keep = req.keep_alive();
                auto host = req.find(http::field::host);

                if (req.version() != 11 || host == req.end() || host->value().empty() ||
                    req.count(http::field::host) != 1 || req.target().empty() ||
                    req.target().front() != '/' || req.method() == http::verb::connect ||
                    req.find(http::field::upgrade) != req.end() || !strip_hop_headers(req)) {
                    co_await send_error(http::status::bad_request,
                                        "unsupported or malformed request\n");
                    break;
                }
                req.erase("Forwarded");
                req.erase("X-Forwarded-For");
                req.erase("X-Forwarded-Proto");
                req.erase("X-Forwarded-Host");
                req.set("X-Forwarded-For", client.socket().remote_endpoint().address().to_string());
                req.set("X-Forwarded-Proto", "http");
                req.prepare_payload();
                auto response = co_await forward(req);
                response.version(11);
                response.keep_alive(keep && !draining && !owner->stopping.load());
                // HEAD error responses also carry metadata but never body octets.
                if (req.method() == http::verb::head) {
                    response.body().clear();
                }
                const bool again = response.keep_alive();
                client.expires_after(owner->config.timeout);
                co_await http::async_write(client, response,
                                           net::redirect_error(net::use_awaitable, ec));
                upstream.reset();

                if (ec || !again) {
                    break;
                }
            }
        } catch (const std::exception& e) {
            spdlog::warn("event=session_error detail={}", e.what());
        }
        close();
    }
};

void HttpServer::Impl::start() {
    net::co_spawn(
        acceptor.get_executor(),
        [self = shared_from_this()]() -> net::awaitable<void> {
            while (!self->stopping.load()) {
                Error ec;
                auto socket = co_await self->acceptor.async_accept(
                    net::make_strand(self->io), net::redirect_error(net::use_awaitable, ec));

                if (ec) {
                    if (ec == net::error::operation_aborted) {
                        break;
                    }
                    spdlog::warn("event=accept_error detail={}", ec.message());
                    net::steady_timer delay(self->acceptor.get_executor());
                    delay.expires_after(std::chrono::milliseconds(100));
                    co_await delay.async_wait(net::redirect_error(net::use_awaitable, ec));
                    continue;
                }
                auto session = std::make_shared<Session>(self, std::move(socket));
                bool admitted = false;
                {
                    std::lock_guard lock(self->mutex);

                    if (self->sessions.size() < self->config.max_connections &&
                        !self->stopping.load()) {
                        self->sessions[session.get()] = session;
                        admitted = true;
                    }
                }

                if (admitted) {
                    net::co_spawn(
                        session->client.get_executor(),
                        [session]() -> net::awaitable<void> { co_await session->run(); },
                        net::detached);
                } else {
                    session->close();
                }
            }
        },
        net::detached);
}

void HttpServer::Impl::stop() {
    if (stopping.exchange(true)) {
        return;
    }
    net::dispatch(acceptor.get_executor(), [self = shared_from_this()] {
        Error ec;
        self->acceptor.close(ec);

        for (auto& s : self->live_sessions()) {
            s->drain(false);
        }
        self->shutdown_timer.expires_after(self->config.shutdown_timeout);
        self->shutdown_timer.async_wait([self](Error error) {
            if (!error) {
                for (auto& s : self->live_sessions()) {
                    s->drain(true);
                }
            }
        });

        if (self->live_sessions().empty()) {
            self->shutdown_timer.cancel();
        }
    });
}

HttpServer::HttpServer(net::io_context& io, Config c)
    : impl_(std::make_shared<Impl>(io, std::move(c))) {}

HttpServer::~HttpServer() = default;

void HttpServer::start() {
    impl_->start();
}

void HttpServer::stop() {
    impl_->stop();
}
} // namespace lb
