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

        /// move body and convert to string
        std::string body_string();

        /// move body and convert to file
        file body_file(const std::string &file_path);

        /// parse content disposition into tuple of disposition type, name, and filename
        std::tuple<std::string_view, std::string, std::string> disposition() const {
            auto [value, params, _] = parse_options_header(headers[field::content_disposition]);
            return {value, params["name"], params["filename"]};
        }

        /// calculate the serialized size of the part, including the specified boundary
        size_t size(std::string_view boundary) const;

        /// serialize to string
        std::string dump(std::string_view boundary) const;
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

    /// a convenient way to construct a regular name-value part
    /// @example
    /// @code
    /// brb::multipart::Part part = brb::multipart::value{
    ///     .type="form-data",
    ///     .name="foo",
    ///     .value="bar",
    /// };
    /// @endcode
    struct form_value {
        std::string_view name;                                       // optional name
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
    struct form_file {
        std::filesystem::path path;              // path to file
        std::string_view      name         = ""; // optional name
        std::string_view      filename     = ""; // empty means auto
        std::string_view      content_type = ""; // empty means auto

        operator Part() const;
    };

    /// get multipart boundary from headers, empty if not found
    std::string get_boundary(const fields &headers) noexcept {
        auto [value, params, _] = brb::parse_options_header(headers[field::content_type]);
        return value.starts_with("multipart/") ? params["boundary"] : "";
    }

    /// calculate total size of multiparts
    size_t size(std::string_view boundary, const std::vector<Part> &parts) noexcept {
        size_t ret = 2 + boundary.size() + 2 + 2;
        for (auto &part : parts)
            ret += part.size(boundary);
        return ret;
    }

    /// serialize multiparts to string
    std::string dump(std::string_view boundary, const std::vector<Part> &parts) noexcept {
        std::string ret;
        ret.reserve(size(boundary, parts));

        for (auto &part : parts)
            ret += part.dump(boundary);

        ret += "--";
        ret += boundary;
        ret += "--\r\n";
        return ret;
    }
} // namespace brb::multipart

namespace brb::multipart {
    struct Feeder {
        enum class State { boundary, suffix, headers, body, ready, done };

        std::string buffer;
        std::string boundary;
        Part        part{};
        State       state{};

        std::string              root_dir;
        std::vector<std::string> created_files;

        void feed(std::string_view input);
        Part consume();
        void remove_created_files();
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
            boundary = get_boundary(parser.get());
            if (boundary.empty())
                throw std::invalid_argument("no multipart boundary found");
        }

        explicit Reader(Context &c)
            requires(isRequest)
            : Reader(*c.stream, c.buffer, c.parser_buffer()) {}

        virtual ~Reader() {
            remove_created_files();
        }

        awaitable<std::optional<Part>> next();

        awaitable<Part> get(std::string_view name);

    private:
        std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream;
        flat_buffer                                       &flat_buffer;
        parser<isRequest, buffer_body>                    &parser;
        std::unordered_map<std::string, Part>              parts;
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

        /// write a single part
        awaitable<void> write(const Part &, bool more = true) const;

        /// write the closing boundary
        awaitable<void> finish() const {
            const std::string_view crlf = "\r\n", ddash = "--";

            std::string foot;
            foot.append(ddash);
            foot.append(boundary);
            foot.append(ddash);
            foot.append(crlf);
            co_await write_chunk(foot, false);
        }

        std::string boundary;

    private:
        std::conditional_t<isSSL, ssl_stream, tcp_stream> &stream;
        message<isRequest, buffer_body>                   &message;
        serializer<isRequest, buffer_body>                &serializer;

        awaitable<void> write_chunk(std::string_view chunk, bool more) const;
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
auto brb::multipart::Reader<isSSL, isRequest>::next() -> awaitable<std::optional<Part>> {
    char buffer[8192];

    for (;;) {
        if (state == State::ready)
            co_return consume();

        if (state == State::done)
            co_return std::nullopt;

        auto &body = parser.get().body();
        body.data  = buffer;
        body.size  = sizeof(buffer);

        boost::system::error_code ec;

        co_await async_read_some(stream, flat_buffer, parser, asio::redirect_error(ec));
        size_t len = sizeof(buffer) - body.size;
        if (ec && ec != http::error::need_buffer)
            throw boost::system::system_error(ec);

        std::string_view input(buffer, len);
        feed(input);
    }
}

template <bool isSSL, bool isRequest>
auto brb::multipart::Reader<isSSL, isRequest>::get(std::string_view name) -> awaitable<Part> {
    if (auto it = parts.find(std::string(name)); it != parts.end())
        co_return std::move(it->second);

    while (true) {
        auto opart = co_await next();
        if (!opart.has_value())
            break;

        auto &part          = *opart;
        auto [_, pname, __] = part.disposition();
        if (pname == name)
            co_return std::move(part);

        parts[pname] = std::move(part);
    }

    throw std::invalid_argument("no part named" + std::string(name));
}

template <bool isSSL, bool isRequest>
auto brb::multipart::Writer<isSSL, isRequest>::write(const Part &part, bool more) const -> awaitable<void> {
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
    co_await write_chunk(head, true);

    if (auto f = std::get_if<brb::file>(&part.body)) {
        auto &file = *f;
        for (std::array<char, 64 * 1024> buf;;) {
            auto sv = file_read_to(file, {buf.data(), buf.size()});
            if (sv.empty())
                break;
            co_await write_chunk(sv, true);
        }
    } else {
        co_await write_chunk(std::get<std::string>(part.body), true);
    }

    std::string foot = std::string(crlf);
    if (!more) {
        foot.append(ddash);
        foot.append(boundary);
        foot.append(ddash);
        foot.append(crlf);
    }
    co_await write_chunk(foot, more);
}

template <bool isSSL, bool isRequest>
auto brb::multipart::Writer<isSSL, isRequest>::write_chunk(std::string_view chunk, bool more) const -> awaitable<void> {
    auto &body = message.body();
    body.data  = const_cast<char *>(chunk.data());
    body.size  = chunk.size();
    body.more  = more;

    beast::error_code ec;
    co_await async_write(stream, serializer, asio::redirect_error(ec));
    if (ec && ec != error::need_buffer)
        throw boost::system::system_error(ec);
}
