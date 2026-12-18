#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <iostream>
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;

net::awaitable<void> serve(tcp::socket socket, std::string id) {
    try {
        beast::tcp_stream stream(std::move(socket));
        beast::flat_buffer buffer;

        for (;;) {
            http::request_parser<http::string_body> p;
            p.body_limit(64 * 1024 * 1024);
            stream.expires_after(std::chrono::seconds(30));
            co_await http::async_read(stream, buffer, p, net::use_awaitable);
            auto req = p.release();
            http::response<http::string_body> res(http::status::ok, 11);
            res.set("X-Backend", id);
            res.set(http::field::content_type, "text/plain");
            res.keep_alive(req.keep_alive());
            res.body() = req.target() == "/health"
                             ? "ok\n"
                             : id + " " + std::string(req.target()) + "\n" + req.body();
            res.prepare_payload();
            co_await http::async_write(stream, res, net::use_awaitable);

            if (!res.keep_alive()) {
                break;
            }
        }
    } catch (const boost::system::system_error&) {
    }
}

int main(int argc, char** argv) {
    try {
        if (argc != 3) {
            return 2;
        }
        auto port = std::stoul(argv[1]);

        if (!port || port > 65535) {
            return 2;
        }
        net::io_context io;
        tcp::acceptor acceptor(
            io, {net::ip::make_address("0.0.0.0"), static_cast<unsigned short>(port)});
        net::co_spawn(
            io,
            [&]() -> net::awaitable<void> {
                for (;;) {
                    auto s = co_await acceptor.async_accept(net::use_awaitable);
                    net::co_spawn(io, serve(std::move(s), argv[2]), net::detached);
                }
            },
            net::detached);
        io.run();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';

        return 1;
    }
}
