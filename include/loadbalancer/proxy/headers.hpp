#pragma once
#include <algorithm>
#include <boost/beast/http.hpp>
#include <cctype>
#include <string>
#include <vector>

namespace lb {
namespace http = boost::beast::http;

// RFC 9110 connection options name fields that must not cross this hop.
template <class Message> bool strip_hop_headers(Message& message) {
    std::vector<std::string> names;

    for (const auto& field : message) {
        if (field.name() == http::field::connection) {
            std::string value(field.value());
            std::size_t begin = 0;

            while (begin < value.size()) {
                auto end = value.find(',', begin);

                if (end == std::string::npos) {
                    end = value.size();
                }
                auto token = value.substr(begin, end - begin);
                token.erase(0, token.find_first_not_of(" \t"));
                auto last = token.find_last_not_of(" \t");

                if (last != std::string::npos) {
                    token.erase(last + 1);
                }
                std::transform(token.begin(), token.end(), token.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

                if (token == "host" || token == "content-length" || token == "transfer-encoding") {
                    return false;
                }

                if (!token.empty()) {
                    names.push_back(std::move(token));
                }
                begin = end + 1;
            }
        }
    }

    for (const auto& name : names) {
        message.erase(name);
    }

    for (auto name : {"Connection", "Keep-Alive", "Proxy-Authenticate", "Proxy-Authorization", "TE",
                      "Trailer", "Transfer-Encoding", "Upgrade", "Proxy-Connection"}) {
        message.erase(name);
    }

    return true;
}
} // namespace lb
