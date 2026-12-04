module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/asio/ssl.hpp>
#include <filesystem>

export module brb.multipart;
import brb;

export namespace brb::multipart {
    struct Part {
        fields                          headers;
        std::variant<std::string, file> body;

        size_t size(std::string_view boundary, bool more = true) const;

        std::string dump(std::string_view boundary, bool more = true) const;
    };

    struct value {
        std::string_view type;
        std::string_view name = "";
        std::string      value;
        std::string_view content_type = "text/plain; charset=utf-8";

        operator Part() const;
    };

    struct file {
        std::string_view      type;
        std::filesystem::path path;
        std::string_view      name         = "";
        std::string_view      filename     = "";
        std::string_view      content_type = "";

        operator Part() const;
    };

    std::string get_boundary(const fields &headers);
    size_t      size_of(const std::vector<Part> &parts, std::string_view boundary);

    class Parser {
    public:
        template <bool isRequest>
        Parser(tcp_stream &stream, flat_buffer &flat_buffer, parser<isRequest, buffer_body> &parser, std::string boundary)
            : stream(&stream)
            , flat_buffer(flat_buffer)
            , boundary(std::move(boundary)) {
            if constexpr (isRequest) {
                req_parser = &parser;
            } else {
                res_parser = &parser;
            }
        }

        template <bool isRequest>
        Parser(
            asio::ssl::stream<tcp_stream>  &ssl_stream,
            flat_buffer                    &flat_buffer,
            parser<isRequest, buffer_body> &parser,
            std::string                     boundary
        )
            : ssl_stream(&ssl_stream)
            , flat_buffer(flat_buffer)
            , boundary(std::move(boundary)) {
            if constexpr (isRequest) {
                req_parser = &parser;
            } else {
                res_parser = &parser;
            }
        }

        explicit Parser(Context &c)
            : stream(c.stream.get())
            , flat_buffer(c.buffer)
            , req_parser(&c.parser_buffer())
            , boundary(get_boundary(c.req())) {}

        // parsed part or error if not empty
        awaitable<Part> get();

        bool is_done() const;

    private:
        tcp_stream                    *stream     = nullptr;
        asio::ssl::stream<tcp_stream> *ssl_stream = nullptr;
        flat_buffer                   &flat_buffer;
        request_parser<buffer_body>   *req_parser = nullptr;
        response_parser<buffer_body>  *res_parser = nullptr;

        std::string buffer;
        int         state = 0;
        std::string boundary;
        Part        part;

        std::string feed(std::string_view input);
    };

    class Writer {
    public:
        template <bool isRequest>
        Writer(
            std::string                               boundary,
            tcp_stream                               &stream,
            http::message<isRequest, buffer_body>    &message,
            http::serializer<isRequest, buffer_body> &serializer
        )
            : boundary(std::move(boundary))
            , stream(&stream) {
            if constexpr (isRequest) {
                req_message    = &message;
                req_serializer = &serializer;
            } else {
                res_message    = &message;
                res_serializer = &serializer;
            }
        }

        template <bool isRequest>
        Writer(
            std::string                               boundary,
            asio::ssl::stream<tcp_stream>            &ssl_stream,
            http::message<isRequest, buffer_body>    &message,
            http::serializer<isRequest, buffer_body> &serializer
        )
            : boundary(std::move(boundary))
            , ssl_stream(&ssl_stream) {
            if constexpr (isRequest) {
                req_message    = &message;
                req_serializer = &serializer;
            } else {
                res_message    = &message;
                res_serializer = &serializer;
            }
        }

        Writer(std::string boundary, Context &c)
            : boundary(std::move(boundary))
            , stream(c.stream.get()) {
            auto [res, ser] = c.response_buffer();
            res_message     = &res;
            res_serializer  = &ser;
        }

        awaitable<void> write(const Part &, bool more) const;

        std::string boundary;

    private:
        tcp_stream                           *stream         = nullptr;
        asio::ssl::stream<tcp_stream>        *ssl_stream     = nullptr;
        http::message<false, buffer_body>    *res_message    = nullptr;
        http::message<true, buffer_body>     *req_message    = nullptr;
        http::serializer<false, buffer_body> *res_serializer = nullptr;
        http::serializer<true, buffer_body>  *req_serializer = nullptr;
    };
} // namespace brb::multipart


auto brb::multipart::Writer::write(const Part &part, bool more) const -> awaitable<void> {
    auto w = [&](std::string_view sv, bool more = true) -> awaitable<void> {
        auto &body = req_message ? req_message->body() : res_message->body();
        body.data  = const_cast<char *>(sv.data());
        body.size  = sv.size();
        body.more  = more;

        beast::error_code ec;
        if (req_serializer) {
            if (stream)
                co_await http::async_write(*stream, *req_serializer, asio::redirect_error(ec));
            else
                co_await http::async_write(*ssl_stream, *req_serializer, asio::redirect_error(ec));
        } else {
            if (stream)
                co_await http::async_write(*stream, *res_serializer, asio::redirect_error(ec));
            else
                co_await http::async_write(*ssl_stream, *res_serializer, asio::redirect_error(ec));
        }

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
