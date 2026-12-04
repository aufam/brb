module;

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>

module brb.sse;

static std::optional<brb::SSE> feed_sse(std::string_view input, std::string &buffer, bool &sse_has_data, brb::SSE &sse) {
    buffer.append(input);

    for (;;) {
        const auto pos = buffer.find('\n');

        if (pos == std::string::npos)
            return std::nullopt;

        std::string line = buffer.substr(0, pos);
        buffer.erase(0, pos + 1);

        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (line.empty()) {
            if (!sse_has_data)
                continue;

            if (!sse.data.empty() && sse.data.back() == '\n')
                sse.data.pop_back();

            sse_has_data = false;

            return std::exchange(sse, {});
        }

        if (line.front() == ':')
            continue;

        const auto colon = line.find(':');

        std::string_view field = line;
        std::string_view value;

        if (colon != std::string_view::npos) {
            field = std::string_view(line).substr(0, colon);
            value = std::string_view(line).substr(colon + 1);

            if (!value.empty() && value.front() == ' ')
                value.remove_prefix(1);
        }

        if (field == "event") {
            sse.event.assign(value);
        } else if (field == "data") {
            sse.data.append(value);
            sse.data.push_back('\n');
            sse_has_data = true;
        } else if (field == "id") {
            if (value.find('\0') == std::string_view::npos)
                sse.id.assign(value);
        } else if (field == "retry") {
            // Parse only if entirely decimal.
            std::uint64_t retry = 0;

            if (!value.empty()) {
                bool valid = true;

                for (char c : value) {
                    if (c < '0' || c > '9') {
                        valid = false;
                        break;
                    }

                    retry = retry * 10 + static_cast<unsigned>(c - '0');
                }

                if (valid)
                    sse.retry = std::chrono::milliseconds(retry);
            }
        }
    }
}

auto brb::SSEParser::get() -> awaitable<SSE> {
    char buffer[8192];

    for (;;) {
        auto &body = req_parser ? req_parser->get().body() : res_parser->get().body();
        body.data  = buffer;
        body.size  = sizeof(buffer);

        boost::system::error_code ec;
        size_t                    len;
        if (req_parser) {
            if (stream)
                len = co_await async_read_some(*stream, flat_buffer, *req_parser, boost::asio::redirect_error(ec));
            else
                len = co_await async_read_some(*ssl_stream, flat_buffer, *req_parser, boost::asio::redirect_error(ec));
        } else {
            if (stream)
                len = co_await async_read_some(*stream, flat_buffer, *res_parser, boost::asio::redirect_error(ec));
            else
                len = co_await async_read_some(*ssl_stream, flat_buffer, *res_parser, boost::asio::redirect_error(ec));
        }

        if (ec && ec != http::error::need_buffer)
            throw boost::system::system_error(ec);

        std::string_view input(buffer, len);
        if (auto result = feed_sse(input, this->buffer, sse_has_data, sse))
            co_return std::move(*result);

        if (req_parser ? req_parser->is_done() : res_parser->is_done())
            throw std::runtime_error("SSE stream ended before a complete event");
    }
}

std::string brb::SSE::dump() const {
    if (event.empty() && data.empty())
        return {};

    std::string out;
    out.reserve(6 + id.size() + 9 + event.size() + 8 + data.size() + 9 + 8 + 2);

    if (!id.empty())
        out += "id: " + id + "\r\n";

    if (!event.empty())
        out += "event: " + event + "\r\n";

    if (!data.empty())
        out += "data: " + data + "\r\n";

    if (retry.has_value())
        out += "retry: " + std::to_string(retry->count()) + "\r\n";

    out += "\r\n";

    return out;
}
