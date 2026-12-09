module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>
#include <filesystem>

export module brb;

export namespace brb {
    /// owns the request and response, executes handler chains
    struct Context;

    /// manages middleware, HTTP verb routes, and wildcard path segments
    struct Router;

    /// extends Router with listener and connection management
    struct Engine;

    struct Cookie;

    using Handler = std::function<boost::asio::awaitable<void>(Context &)>;

    extern "C++" const char *version();

    namespace asio  = boost::asio;
    namespace beast = boost::beast;
    namespace http  = boost::beast::http;
    namespace ws    = boost::beast::websocket;
    namespace urls  = boost::urls;

    using boost::asio::awaitable;
    using boost::asio::ip::tcp;

    using boost::asio::buffer;
    using boost::beast::buffers_to_string;
    using boost::beast::flat_buffer;

    using boost::beast::tcp_stream;
    using ssl_stream = boost::asio::ssl::stream<boost::beast::tcp_stream>;
    using ws_stream  = boost::beast::websocket::stream<tcp_stream>;
    using wss_stream = boost::beast::websocket::stream<ssl_stream>;

    template <bool ssl>
    struct stream;

    template <>
    struct stream<true> {
        using type = ssl_stream;
    };

    template <>
    struct stream<false> {
        using type = tcp_stream;
    };

    template <bool ssl>
    using stream_t = typename stream<ssl>::type;

    using request_header  = boost::beast::http::request_header<boost::beast::http::fields>;
    using response_header = boost::beast::http::response_header<boost::beast::http::fields>;

    using boost::beast::file;
    using boost::beast::file_mode;

    using boost::beast::http::buffer_body;
    using boost::beast::http::empty_body;
    using boost::beast::http::file_body;
    using boost::beast::http::string_body;

    using boost::beast::http::error;
    using boost::beast::http::message;
    using boost::beast::http::parser;
    using boost::beast::http::serializer;

    using boost::beast::http::request;
    using boost::beast::http::request_parser;
    using boost::beast::http::request_serializer;
    using boost::beast::http::response;
    using boost::beast::http::response_parser;
    using boost::beast::http::response_serializer;

    using boost::beast::http::field;
    using boost::beast::http::fields;
    using boost::beast::http::status;
    using boost::beast::http::verb;

    using boost::beast::http::string_to_field;
    using boost::beast::http::string_to_verb;
    using boost::beast::http::to_string;

    using boost::beast::http::async_read;
    using boost::beast::http::async_read_some;
    using boost::beast::http::async_write;
    using boost::beast::http::async_write_some;
    using boost::beast::http::read;
    using boost::beast::http::read_some;
    using boost::beast::http::write;
    using boost::beast::http::write_some;

    using boost::beast::http::async_read_header;
    using boost::beast::http::async_write_header;
    using boost::beast::http::read_header;
    using boost::beast::http::write_header;

    using URL = boost::urls::url;

    struct ParsedOptionsHeader {
        std::string_view                                  value;
        std::unordered_map<std::string_view, std::string> params;
        std::string_view                                  next;
    };
    ParsedOptionsHeader parse_options_header(std::string_view sv, bool no_value = false) noexcept;

    /// deduce mime type of an extension or `application/octet-stream`
    std::string_view mime_type(std::string_view extension);

    /// deduce file extension of a mime type or `bin`
    std::string_view file_extension(std::string_view mime_type);
} // namespace brb

struct brb::Cookie {
    enum class SameSite { Unspecified, Strict, Lax, None };

    std::string name;
    std::string value;

    std::string path    = "";
    std::string domain  = "";
    std::string expires = "";

    int      max_age     = -1;
    bool     secure      = false;
    bool     http_only   = false;
    SameSite same_site   = SameSite::Unspecified;
    bool     partitioned = false;

    std::unordered_map<std::string, std::string> others = {};

    std::string   dump() const;
    static Cookie parse(std::string_view);
};

struct brb::Context {
    friend Engine;
    friend Router;

    std::shared_ptr<tcp_stream> stream;       ///< shared tcp stream instance
    flat_buffer                 buffer;       ///< request buffer
    URL                         url;          ///< parsed url from request header
    std::string                 url_path;     ///< string view to decoded url path
    std::string_view            matched_path; ///< currently matched path that being processed by a handler


    /*
     * local variable setter and getter
     */

    /// set local variable for this context
    template <typename T>
    void set(std::string_view key, T val) {
        vars[std::string(key)] = std::move(val);
    }

    /// get local variable for this context
    template <typename T = std::string_view>
    decltype(auto) get(std::string_view key) const;

    /// get local variable for this context
    template <typename T = std::string_view>
    decltype(auto) get(std::string_view key);

    /// get local variable for this context
    template <typename T>
    T get_or(std::string_view key, T default_value) const;


    /*
     * keep alive getter and setter
     */

    /// returns true if the response semantic indicates keep-alive
    bool keep_alive() const {
        return std::visit([](auto &res) { return res.keep_alive(); }, r);
    }

    /// set the keep alive response semantic option
    void keep_alive(bool v) {
        std::visit([v](auto &res) { return res.keep_alive(v); }, r);
    }


    /*
     * request and response headers
     */

    /// get parsed request header
    const request_header &req() const;

    /// get current response header
    response_header &res();


    /*
     * next and abort
     */

    /// invoke next handler
    awaitable<void> next();

    /// disable `c.next()` and `c.write_response()`
    void abort() {
        aborted = true;
    }


    /*
     * response variants
     */

    /// Get the response as an empty-body response.
    ///
    /// If the current response uses another supported body type, its response
    /// metadata is preserved and the body is discarded.
    response<empty_body> &response_empty();

    /// Get the response as a string-body response.
    ///
    /// An empty body is converted directly. A file body is read completely into
    /// memory.
    ///
    /// @throws std::runtime_error if the file cannot be read or the response body is buffer body
    response<string_body> &response_string(std::optional<std::string> body = std::nullopt);

    /// Get the response as a file-body response.
    ///
    /// An empty body is converted directly. A string body is written to the
    /// specified file. If the current response is already a file body, an
    /// optional filepath can be used to reopen it from that file.
    ///
    /// @param filepath If not empty, path of the file to use for the response body.
    /// @throws std::runtime_error if a string body is converted without a
    ///         filepath, or if the file cannot be opened or written.
    response<file_body> &response_file(const std::string &filepath = "");

    /// Get a pair of response buffer-body and its serializer
    ///
    /// An empty body is converted directly. Other body types cannot be converted
    /// because buffer_body does not own the memory referenced by its buffer.
    ///
    /// The serializer is created on first use.
    std::pair<response<buffer_body> &, response_serializer<buffer_body> &> response_buffer();


    /*
     * request parser variants
     */

    /// get request parser as empty-body request
    request_parser<empty_body> &parser_empty();

    /// Get the request parser as a string-body request.
    ///
    /// If the parser has not yet been materialized, it is converted to a
    /// string-body parser. A file-body parser is converted by reading its
    /// contents into the string body.
    ///
    /// @throws std::runtime_error if the parser has already been converted to
    ///         a buffer-body parser, if a completed file-body parser is being
    ///         converted, if reading the file fails, or if the parser state
    ///         is unknown.
    request_parser<string_body> &parser_string();

    /// Get the request parser as a file-body request.
    ///
    /// If the parser has not yet been materialized, it is converted to a
    /// file-body parser. If @p filepath is non-empty, the file body is opened
    /// for writing at that path. An existing file-body parser may also be
    /// redirected to a new file when @p filepath is provided.
    ///
    /// @param filepath Path to the file used as the request body. If empty,
    ///                 no file is opened or changed.
    ///
    /// @throws std::runtime_error if the parser has already been converted to
    ///         a string-body or buffer-body parser, if opening the file fails,
    ///         or if the parser state is unknown.
    request_parser<file_body> &parser_file(const std::string filepath = "");

    /// get request parser as buffer-body request
    request_parser<buffer_body> &parser_buffer();


    /*
     * header operations
     */

    bool accepts(std::string_view media_type) const;
    bool accepts_encoding(std::string_view encoding) const;
    bool is_encoded(std::string_view encoding) const;

    void vary(std::string_view value);

    void vary(field value) {
        vary(to_string(value));
    }

    std::string cookie(std::string_view name) const {
        auto cookie = Cookie::parse(req()[field::cookie]);
        if (cookie.name == name)
            return cookie.value;

        return "";
    }

    void set_cookie(const Cookie &cookie) {
        res().set(field::set_cookie, cookie.dump());
    }


    /*
     * stream setups
     */

    /// @brief Configures the response for Server-Sent Events (SSE).
    ///
    /// Sets the content type to `text/event-stream` and enables HTTP chunked
    /// transfer encoding for streaming events.
    std::pair<response<buffer_body> &, response_serializer<buffer_body> &>
    set_event_stream(std::string_view content_type = "text/event-stream", bool chunked_transfer_encoding = true) {
        auto [res, ser] = response_buffer();
        res.set(field::content_type, content_type);
        res.chunked(chunked_transfer_encoding);
        return {res, ser};
    }

    /// @brief Configures the response for a multipart stream.
    ///
    /// Sets the content type to `multipart/mixed` with the specified boundary
    /// and enables HTTP chunked transfer encoding for streaming parts.
    ///
    /// @param boundary The boundary used to separate multipart body parts.
    std::pair<response<buffer_body> &, response_serializer<buffer_body> &> set_multipart_stream(
        std::string_view boundary, const std::string &multipart_mime = "mixed", bool chunked_transfer_encoding = true
    ) {
        auto [res, ser] = response_buffer();
        res.set(field::content_type, "multipart/" + multipart_mime + "; boundary=" + std::string(boundary));
        res.chunked(chunked_transfer_encoding);
        return {res, ser};
    }


    /*
     * writers
     */

    /// @brief Writes a chunk of the response body using a streaming serializer.
    ///
    //// The supplied data is written immediately and must remain valid until the
    /// asynchronous write completes. When @p more is true, the response remains
    /// open for subsequent chunks. When @p more is false, this chunk marks the
    /// end of the response body.
    ///
    /// @param data The response body data to write.
    /// @param more Whether additional body data will be written after this chunk.
    ///
    /// @throws boost::system::system_error If the write fails with an error other
    /// than error::need_buffer.
    awaitable<void> write_chunk(std::string_view data, bool more);

    /// Writes the stored HTTP response to the underlying stream.
    ///
    /// Prepares the payload before writing responses using `empty_body`,
    /// `string_body`, or `file_body`. Responses using `buffer_body` are not
    /// written by this function and are expected to be handled separately.
    ///
    /// @throws boost::system::system_error if the asynchronous write fails.
    awaitable<void> write_response();


    /*
     * renderers
     */

    awaitable<void> render_string(status status, std::string body, std::string_view content_type) {
        auto &res = response_string();
        res.result(status);
        res.set(brb::field::content_type, content_type);
        res.body() = std::move(body);
        co_await write_response();
    }

    awaitable<void> render_file(status status, std::filesystem::path path, std::string_view content_type) {
        auto &res = response_file(path.string());
        res.result(status);
        res.set(brb::field::content_type, content_type.empty() ? mime_type(path.extension().string()) : content_type);
        co_await write_response();
    }

    awaitable<void> redirect(std::string_view location, status status = status::see_other) {
        res().set(brb::field::location, location);
        res().result(status);
        co_await write_response();
    }

    awaitable<void>
    HTML(std::string body, status status = status::ok, std::string_view content_type = "text/html; charset=utf-8") {
        co_await render_string(status, std::move(body), content_type);
    }

    awaitable<void>
    JSON(std::string body, status status = status::ok, std::string_view content_type = "application/json; charset=utf-8") {
        co_await render_string(status, std::move(body), content_type);
    }

    awaitable<void>
    protobuf(std::string body, status status = status::ok, std::string_view content_type = "application/protobuf") {
        co_await render_string(status, std::move(body), content_type);
    }

    awaitable<void> msgpack(std::string body, status status = status::ok, std::string_view content_type = "application/msgpack") {
        co_await render_string(status, std::move(body), content_type);
    }

private:
    using empty_parser_t  = request_parser<empty_body>;
    using string_parser_t = std::unique_ptr<request_parser<string_body>>;
    using file_parser_t   = std::unique_ptr<request_parser<file_body>>;
    using buffer_parser_t = std::unique_ptr<request_parser<buffer_body>>;
    using serializer_t    = std::unique_ptr<response_serializer<buffer_body>>;

    std::variant<empty_parser_t, string_parser_t, file_parser_t, buffer_parser_t>                         parser;
    std::variant<response<empty_body>, response<string_body>, response<file_body>, response<buffer_body>> r;
    serializer_t                                                                                          serializer;

    std::unordered_map<std::string, std::any>         vars;
    std::vector<std::pair<std::string_view, Handler>> handlers;
    size_t                                            idx     = 0;
    bool                                              aborted = false;
};

template <typename T>
decltype(auto) brb::Context::get(std::string_view key) const {
    auto &value = vars.at(std::string(key));

    if constexpr (std::is_same_v<T, std::string_view>) {
        std::string_view sv;
        if (value.type() == typeid(std::string)) {
            sv = std::any_cast<const std::string &>(value);
        } else if (value.type() == typeid(const char *)) {
            sv = std::any_cast<const char *>(value);
        } else {
            sv = std::any_cast<std::string_view>(value);
        }

        return sv;
    } else {
        return std::any_cast<const T &>(value);
    }
}

template <typename T>
decltype(auto) brb::Context::get(std::string_view key) {
    auto &value = vars.at(std::string(key));

    if constexpr (std::is_same_v<T, std::string_view>) {
        std::string_view sv;
        if (value.type() == typeid(std::string)) {
            sv = std::any_cast<const std::string &>(value);
        } else if (value.type() == typeid(const char *)) {
            sv = std::any_cast<const char *>(value);
        } else {
            sv = std::any_cast<std::string_view>(value);
        }

        return sv;
    } else {
        return std::any_cast<T &>(value);
    }
}

template <typename T>
T brb::Context::get_or(std::string_view key, T default_value) const {
    if (vars.count(std::string(key)))
        return get(key);
    return std::move(default_value);
}


struct brb::Router {
    std::vector<Handler>                           middleware; ///< executed before route handlers
    std::unordered_map<std::string_view, Router>   children;   ///< child routers indexed by literal path segments
    std::unordered_map<verb, std::vector<Handler>> routes;     ///< route handlers

    struct Wildcard {
        std::string             name;   ///< parameter name
        std::unique_ptr<Router> router; ///< child router for the wildcard segment
    } wildcard;                         ///< child router matching a named path parameter

    /// append middleware handlers to current router
    void use(std::convertible_to<brb::Handler> auto... handlers) {
        (middleware.push_back(std::move(handlers)), ...);
    }

    /// get or create a child router
    Router &group(std::string_view pattern);

    /// register route handlers given method and pattern
    void route(verb method, std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        group(pattern).routes[method] = {std::move(handlers)...};
    }

    /// handle one stream session, returns true if keep alive
    /// @param stream shared tcp stream instance
    /// @param body_limit maximum request body size in bytes; nullopt leaves default; negative values disable the limit
    /// @param not_found not found fallback or do nothing
    /// @throw boost::system::system_error
    auto handle(std::shared_ptr<tcp_stream> stream, std::optional<int64_t> body_limit = {}, Handler not_found = {}) const
        -> awaitable<bool>;

    /// match c.req() and assign to c.handlers
    void match(Context &c, Handler not_found = {}) const;

    void GET(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::get, pattern, std::move(handlers)...);
    }

    void POST(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::post, pattern, std::move(handlers)...);
    }

    void PUT(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::put, pattern, std::move(handlers)...);
    }

    void DELETE(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::delete_, pattern, std::move(handlers)...);
    }

    void PATCH(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::patch, pattern, std::move(handlers)...);
    }

    void OPTIONS(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::options, pattern, std::move(handlers)...);
    }

    void HEAD(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::head, pattern, std::move(handlers)...);
    }
};

struct brb::Engine : Router {
    explicit Engine(asio::io_context &io)
        : acceptor(io) {}

    explicit Engine(asio::ip::tcp::acceptor acceptor)
        : acceptor(std::move(acceptor)) {}

    struct run_opts {
        std::string            host                 = {}; // leave empty if you already setup the acceptor
        asio::ip::port_type    port                 = 80;
        int                    backlog              = asio::socket_base::max_listen_connections;
        std::vector<int>       cancellation_signals = {};
        std::optional<int64_t> body_limit           = {};
        Handler                not_found            = Engine::not_found;
    };

    /// run the engine
    auto run(const run_opts &) -> awaitable<void>;

    /// close acceptor and all streams
    void close();

    bool is_stopped() const;

    /// add a connection to be managed by the engine
    void add(std::shared_ptr<tcp_stream>);
    void add(std::shared_ptr<ws_stream>);

    /// remove a connection to be managed by the engine
    void remove(std::shared_ptr<tcp_stream>);
    void remove(std::shared_ptr<ws_stream>);

protected:
    auto async_work(std::shared_ptr<tcp_stream> stream, const run_opts &opts) -> awaitable<void>;
    auto async_cancel(const std::vector<int> &cancellation_signals) -> awaitable<void>;

    static auto not_found(Context &) -> awaitable<void>;

    asio::ip::tcp::acceptor                          acceptor;
    mutable std::mutex                               mtx;
    mutable std::vector<std::shared_ptr<tcp_stream>> streams;
    mutable std::vector<std::shared_ptr<ws_stream>>  ws_streams;

    bool stopped{false};
};

export namespace brb::middlewares {
    struct request_reader {
        bool string_body = false;
        bool file_body   = false;

        awaitable<void> operator()(Context &) const;
    };

    struct require_method {
        verb    method;
        Handler on_not_allowed = nullptr; ///< 405 if null

        awaitable<void> operator()(Context &) const;
    };

    struct require_methods {
        std::vector<verb> methods;
        Handler           on_not_allowed = nullptr; ///< 405 if null

        awaitable<void> operator()(Context &) const;
    };

    struct require_content_type {
        std::vector<std::string> content_types;
        Handler                  on_unsupported = nullptr; ///< 415 if null

        awaitable<void> operator()(Context &) const;
    };

    struct logger {
        std::ostream &stream = std::cout;

        void log(Context &c, const auto &...messages) const {
            const auto ep = c.stream->socket().remote_endpoint();
            stream << "[" << ep.address().to_string() << ":" << ep.port() << "]";
            ((stream << ' ' << messages), ...);
            stream << std::endl;
        }

        awaitable<void> operator()(Context &) const;
    };

    struct recover {
        std::ostream &stream = std::cerr;

        awaitable<void> operator()(Context &) const;
    };

    struct timeout {
        std::chrono::steady_clock::duration duration;

        awaitable<void> operator()(Context &) const;
    };

    struct cors {
        std::vector<std::string> origins;
        std::vector<verb>        methods;
        std::vector<field>       headers;

        std::chrono::seconds max_age{};
        bool                 credentials = false;

        awaitable<void> operator()(Context &) const;

        bool allowed_origin(std::string_view origin) const {
            if (std::ranges::find(origins, "*") != origins.end())
                return true;

            return std::ranges::find(origins, origin) != origins.end();
        }

        bool allowed_method(verb method) const {
            return std::ranges::find(methods, method) != methods.end();
        }

        bool allowed_header(std::string_view name) const {
            auto field = string_to_field(name);
            return field != field::unknown && std::ranges::find(headers, field) != headers.end();
        }
    };
} // namespace brb::middlewares


/*
 * private helpers
 */

namespace brb {
    template <typename F>
    class defer;

    struct PathCursor;

    bool iequals(std::string_view a, std::string_view b);

    std::string_view trim(std::string_view value);
} // namespace brb

template <typename F>
class brb::defer {
public:
    defer(F fn)
        : fn(std::move(fn)) {}
    F fn;
    ~defer() {
        fn();
    }
};

struct brb::PathCursor {
    explicit PathCursor(std::string_view path)
        : path(path) {
        if (path.starts_with('/') || path.empty()) {
            offset++;
        }
    }

    const std::string_view path;
    std::size_t            offset = 0;

    std::string_view remaining() const {
        return offset > path.size() ? "" : path.substr(offset);
    }

    std::string_view consumed() const {
        return offset > path.size() ? path : path.substr(0, offset);
    }

    std::optional<std::string_view> next_segment() {
        if (offset > path.size())
            return std::nullopt;

        const auto start = offset;
        const auto pos   = path.find('/', start);

        if (pos == std::string_view::npos) {
            offset = path.size() + 1;
            return path.substr(start);
        }

        offset = pos + 1;
        return path.substr(start, pos - start);
    }
};
