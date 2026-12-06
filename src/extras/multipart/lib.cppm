module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <filesystem>

export module brb.multipart;
import brb;

export namespace brb::multipart {
    /// represents a multipart field
    struct Part {
        fields                          headers;
        std::variant<std::string, file> body;

        size_t      size(std::string_view boundary, bool more = true) const;
        std::string dump(std::string_view boundary, bool more = true) const;
    };

    /// a convenient way to construct a regular name-value part
    /// @example
    /// @code
    /// brb::multipart::Part part = brb::multipart::value{
    ///     .type="form-data",
    ///     .name="foo",
    ///     .value="bar",
    /// };
    /// @endcode
    struct value {
        std::string_view type;                                       // multipart disposition type.
        std::string_view name = "";                                  // optional name
        std::string      value;                                      // multipart field body
        std::string_view content_type = "text/plain; charset=utf-8"; // multipart field content type

        operator Part() const;
    };

    /// a convenient way to construct a file part
    /// @example
    /// @code
    /// brb::multipart::Part part = brb::multipart::file{
    ///     .type="attachment",
    ///     .path="path/to/file",
    /// };
    /// @endcode
    struct file {
        std::string_view      type;              // multipart disposition type
        std::filesystem::path path;              // path to file
        std::string_view      name         = ""; // optional name
        std::string_view      filename     = ""; // empty means auto
        std::string_view      content_type = ""; // empty means auto

        operator Part() const;
    };

    /// get multipart boundary from headers, empty if not found
    std::string get_boundary(const fields &headers) noexcept {
        auto [value, params, _] = brb::parse_options_header(headers[field::content_type]);

        if (!value.starts_with("multipart/"))
            return {};

        return params["boundary"];
    }

    /// calculate total size of multiparts
    size_t size_of(std::string_view boundary, const std::vector<Part> &parts) noexcept {
        size_t ret = 2 + boundary.size() + 2 + 2;
        for (size_t i = parts.size(); i > 0; --i)
            ret += parts[i - 1].size(boundary);
        return ret;
    }
} // namespace brb::multipart

namespace brb::multipart {
    enum class MultipartState {
        InitialBoundary = 0,
        BoundarySuffix,
        Headers,
        Body,
        Done,
    };

    struct Feeder {
        std::string    buffer;
        std::string    boundary;
        Part           part;
        MultipartState state{};

        std::string feed(std::string_view input);
    };
} // namespace brb::multipart

export namespace brb::multipart {
    /// multipart asynchronous reader
    template <bool isSSL, bool isRequest>
    class Reader : private Feeder {
    public:
        Reader(
            std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream,
            flat_buffer                                       &flat_buffer,
            parser<isRequest, buffer_body>                    &parser
        )
            : stream(stream)
            , flat_buffer(flat_buffer)
            , parser(parser) {
            boundary = get_boundary(parser);
            if (boundary.empty())
                throw std::invalid_argument("no multipart boundary found");
        }

        explicit Reader(Context &c)
            requires(isRequest)
            : Reader(*c.stream, c.buffer, c.parser_buffer()) {}

        awaitable<Part> read();

        bool done() const {
            return state == MultipartState::Done;
        }

    private:
        std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream;
        flat_buffer                                       &flat_buffer;
        parser<isRequest, buffer_body>                    &parser;
    };

    template <bool isRequest>
    Reader(tcp_stream &, flat_buffer &, parser<isRequest, buffer_body> &) -> Reader<false, isRequest>;

    template <bool isRequest>
    Reader(ssl_stream &, flat_buffer &, parser<isRequest, buffer_body> &) -> Reader<true, isRequest>;

    Reader(Context &) -> Reader<false, true>;

    /// multipart asynchronous writer
    template <bool isSSL, bool isRequest>
    class Writer {
    public:
        Writer(
            std::string                                        boundary,
            std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream,
            message<isRequest, buffer_body>                   &message,
            serializer<isRequest, buffer_body>                &serializer
        )
            : boundary(std::move(boundary))
            , stream(stream)
            , message(message)
            , serializer(serializer) {}

        Writer(std::string boundary, Context &c)
            requires(!isRequest)
            : boundary(std::move(boundary))
            , stream(*c.stream)
            , message(c.response_buffer().first)
            , serializer(c.response_buffer().second) {}

        awaitable<void> write(const Part &, bool more) const;

        std::string boundary;

    private:
        std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream;
        message<isRequest, buffer_body>                   &message;
        serializer<isRequest, buffer_body>                &serializer;
    };

    template <bool isRequest>
    Writer(
        std::string                         boundary,
        tcp_stream                         &stream,
        message<isRequest, buffer_body>    &message,
        serializer<isRequest, buffer_body> &serializer
    ) -> Writer<false, isRequest>;

    template <bool isRequest>
    Writer(
        std::string                         boundary,
        ssl_stream                         &stream,
        message<isRequest, buffer_body>    &message,
        serializer<isRequest, buffer_body> &serializer
    ) -> Writer<true, isRequest>;

    Writer(std::string, Context &) -> Writer<false, false>;
} // namespace brb::multipart


template <bool isSSL, bool isRequest>
auto brb::multipart::Reader<isSSL, isRequest>::read() -> awaitable<Part> {
    char buffer[8192];

    for (;;) {
        if (done()) {
            throw std::runtime_error("No more multipart parts");
        }

        auto &body = parser.get().body();
        body.data  = buffer;
        body.size  = sizeof(buffer);

        boost::system::error_code ec;

        size_t len = co_await async_read_some(stream, flat_buffer, parser, asio::redirect_error(ec));

        if (ec && ec != http::error::need_buffer)
            throw boost::system::system_error(ec);

        /// bytes placed into the body buffer by this read; the async_read_some
        /// return value counts wire bytes (e.g. chunk framing), not body bytes
        const std::string_view input(buffer, len);

        auto result = feed(input);
        if (result.empty())
            continue;

        if (result == "ok") {
            co_return std::move(part);
        } else {
            throw std::runtime_error(result);
        }
    }
}

template <bool isSSL, bool isRequest>
auto brb::multipart::Writer<isSSL, isRequest>::write(const Part &part, bool more) const -> awaitable<void> {
    auto w = [&](std::string_view sv, bool more = true) -> awaitable<void> {
        auto &body = message.body();
        body.data  = const_cast<char *>(sv.data());
        body.size  = sv.size();
        body.more  = more;

        beast::error_code ec;
        co_await async_write(stream, serializer, asio::redirect_error(ec));
        if (ec && ec != error::need_buffer)
            throw boost::system::system_error(ec);
    };

    const std::string_view crlf = "\r\n", ddash = "--", colon = ": ";

    std::string head;
    head.reserve([&]() {
        size_t ret = 2 + boundary.size() + 2; // -- + boundary + crlf

        for (auto const &field : part.headers)
            ret += field.name_string().size() + 2 + field.value().size() + 2; // name + colon + value + crlf

        ret += 2;
        return ret;
    }());

    head.append(ddash);
    head.append(boundary);
    head.append(crlf);

    for (auto const &field : part.headers) {
        head.append(field.name_string());
        head.append(colon);
        head.append(field.value());
        head.append(crlf);
    }

    head.append(crlf);
    co_await w(head);

    if (auto f = std::get_if<brb::file>(&part.body)) {
        auto &file = *f;

        std::array<char, 64 * 1024> buf;
        beast::error_code           ec;

        for (;;) {
            auto n = file.read(buf.data(), buf.size(), ec);
            if (n != 0)
                co_await w({buf.data(), n});

            if (ec)
                throw beast::system_error(ec);

            if (n == 0)
                break;
        }
    } else {
        co_await w(std::get<std::string>(part.body));
    }

    std::string foot = std::string(crlf);
    if (!more) {
        foot.append(ddash);
        foot.append(boundary);
        foot.append(ddash);
        foot.append(crlf);
    }

    co_await w(foot, more);
}
