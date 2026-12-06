module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

export module brb.sse;
import brb;

export namespace brb {
    struct SSE {
        std::string                              event = "";
        std::string                              data  = "";
        std::string                              id    = "";
        std::optional<std::chrono::milliseconds> retry = std::nullopt;

        std::string dump() const;
    };
} // namespace brb

namespace brb {
    struct SSEFeeder {
        enum class State { empty, in_progress, ready };

        std::string buffer;
        SSE         sse;
        State       state = {};

        void feed(std::string_view input);
        SSE  consume();
    };
} // namespace brb

export namespace brb {
    template <bool isSSL, bool isRequest>
    class SSEReader : private SSEFeeder {
    public:
        SSEReader(
            std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream,
            flat_buffer                                       &flat_buffer,
            parser<isRequest, buffer_body>                    &parser
        )
            : stream(stream)
            , flat_buffer(flat_buffer)
            , parser(parser) {}

        explicit SSEReader(Context &c)
            requires(isRequest)
            : stream(*c.stream)
            , flat_buffer(c.buffer)
            , parser(c.parser_buffer()) {}

        awaitable<std::optional<SSE>> next();

    private:
        std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream;
        flat_buffer                                       &flat_buffer;
        parser<isRequest, buffer_body>                    &parser;
    };

    template <bool isRequest>
    SSEReader(tcp_stream &, flat_buffer &, parser<isRequest, buffer_body> &) -> SSEReader<false, isRequest>;

    template <bool isRequest>
    SSEReader(ssl_stream &, flat_buffer &, parser<isRequest, buffer_body> &) -> SSEReader<true, isRequest>;

    SSEReader(Context &) -> SSEReader<false, true>;
} // namespace brb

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

template <bool isSSL, bool isRequest>
auto brb::SSEReader<isSSL, isRequest>::next() -> awaitable<std::optional<SSE>> {
    char buffer[8192];

    for (;;) {
        if (state == State::ready)
            co_return consume();

        if (state == State::empty && parser.is_done())
            co_return std::nullopt;

        auto &body = parser.get().body();
        body.data  = buffer;
        body.size  = sizeof(buffer);

        boost::system::error_code ec;

        size_t len = co_await async_read_some(stream, flat_buffer, parser, asio::redirect_error(ec));

        if (ec && ec != http::error::need_buffer)
            throw boost::system::system_error(ec);

        std::string_view input(buffer, len);
        feed(input);

        if (state == State::in_progress && parser.is_done())
            throw std::runtime_error("SSE stream ended before a complete event");
    }
}
