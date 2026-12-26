module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>

export module brb;

export namespace brb {
    /// session context, owns the request and response, executes handler chains
    struct Context;

    /// manages middleware, HTTP verb routes, and wildcard path segments
    struct Router;

    /// extends `Router` with listener and connection management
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
    using buffer_view = boost::beast::http::buffer_body::value_type;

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

    struct OptionsHeader {
        std::string_view                                  value;
        std::unordered_map<std::string_view, std::string> params;
        std::string_view                                  next;
    };
    OptionsHeader parse_options_header(std::string_view sv, bool no_value = false) noexcept;

    struct AcceptHeader {
        struct Entry {
            std::string_view value;
            float            quality = 1;
        };
        std::vector<Entry> entries;

        std::string_view best() const {
            for (auto [v, q] : entries) {
                if (!v.empty() && q > 0)
                    return v;
            }

            return {};
        }

        float            quality(std::string_view sv) const;
        std::string_view best_match(std::vector<std::string_view> matches, std::string_view default_ = "") const;
    };
    AcceptHeader parse_accept_header(std::string_view sv);

    /// deduce the MIME type from a file extension, defaulting to `application/octet-stream`
    std::string_view mime_type(std::string_view extension);

    /// deduce the file extension from a MIME type, defaulting to `bin`
    std::string_view file_extension(std::string_view mime_type);

    /// open a file using Boost.Beast's file interface
    boost::beast::file open_file(const std::string &path, boost::beast::file_mode);

    /// create and open a temporary file in the system temp directory or specified subdirectory
    /// returns the opened file and its path
    /// caller is responsible for managing the lifetime of the created file
    std::pair<boost::beast::file, std::string> temp_file(const std::string &subdir = "");

    /// explicitly close an open file
    void close_file(boost::beast::file &);

    /// copy the contents of one file to another
    void copy_file(boost::beast::file &from, boost::beast::file &to);

    /// copy a file to the specified destination
    /// optionally overwrite the destination if it already exists
    void copy_file(boost::beast::file &from, const std::string &dest, bool overwrite_existing = false);

    /// write data to a file
    void file_write(boost::beast::file &, std::string_view data);

    /// read up to the specified number of bytes from a file
    /// reads the entire file if max is `std::string::npos`
    auto file_read(const boost::beast::file &, size_t max = std::string::npos) -> std::string;

    /// read file contents into the provided buffer
    /// returns a string view of the bytes read
    auto file_read_to(const boost::beast::file &, buffer_view buffer) -> std::string_view;

    /// seek to the specified offset in a file
    void file_seek(boost::beast::file &, size_t offset);

    /// get the size of a file in bytes
    size_t file_size(const boost::beast::file &);

    /// get the current read or write position in a file
    size_t file_pos(const boost::beast::file &);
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
    std::string                 url_path;     ///< decoded url path
    std::string_view            matched_path; ///< currently matched path that being processed by a handler

private:
    using empty_parser_t     = request_parser<empty_body>;
    using string_parser_t    = request_parser<string_body>;
    using file_parser_t      = request_parser<file_body>;
    using buffer_parser_t    = request_parser<buffer_body>;
    using string_parser_uptr = std::unique_ptr<request_parser<string_body>>;
    using file_parser_uptr   = std::unique_ptr<request_parser<file_body>>;
    using buffer_parser_uptr = std::unique_ptr<request_parser<buffer_body>>;
    std::variant<empty_parser_t, string_parser_uptr, file_parser_uptr, buffer_parser_uptr> parser;

    using empty_response_t  = response<empty_body>;
    using string_response_t = response<string_body>;
    using file_response_t   = response<file_body>;
    using buffer_response_t = response<buffer_body>;
    std::variant<empty_response_t, string_response_t, file_response_t, buffer_response_t> response;

    using serializer_t = response_serializer<buffer_body>;
    std::unique_ptr<serializer_t> serializer;

    std::unordered_map<std::string, std::any>         vars;
    std::vector<std::pair<std::string_view, Handler>> handlers;
    size_t                                            idx     = 0;
    bool                                              aborted = false;

    template <typename F>
    decltype(auto) parser_visit(F &&fn) const {
        return std::visit(
            [&fn](const auto &p) -> decltype(auto) {
                if constexpr (std::is_same_v<std::decay_t<decltype(p)>, empty_parser_t>) {
                    return fn(p);
                } else {
                    return fn(*p);
                }
            },
            parser
        );
    }

    template <typename F1, typename F2, typename F3, typename F4>
    decltype(auto) parser_match(F1 &&f1, F2 &&f2, F3 &&f3, F4 &&f4) {
        return std::visit(
            [&](auto &p) -> decltype(auto) {
                if constexpr (std::is_same_v<std::decay_t<decltype(p)>, empty_parser_t>) {
                    return f1(p);
                } else if constexpr (std::is_same_v<std::decay_t<decltype(p)>, string_parser_uptr>) {
                    return f2(*p);
                } else if constexpr (std::is_same_v<std::decay_t<decltype(p)>, file_parser_uptr>) {
                    return f3(*p);
                } else {
                    return f4(*p);
                }
            },
            parser
        );
    }

    template <typename F1, typename F2, typename F3, typename F4>
    decltype(auto) response_match(F1 &&f1, F2 &&f2, F3 &&f3, F4 &&f4) {
        return std::visit(
            [&](auto &r) -> decltype(auto) {
                if constexpr (std::is_same_v<std::decay_t<decltype(r)>, empty_response_t>) {
                    return f1(r);
                } else if constexpr (std::is_same_v<std::decay_t<decltype(r)>, string_response_t>) {
                    return f2(r);
                } else if constexpr (std::is_same_v<std::decay_t<decltype(r)>, file_response_t>) {
                    return f3(r);
                } else {
                    return f4(r);
                }
            },
            response
        );
    }

public:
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
        return std::visit([](auto &res) { return res.keep_alive(); }, response);
    }

    /// set the keep alive response semantic option
    Context &keep_alive(bool v) {
        std::visit([v](auto &res) { res.keep_alive(v); }, response);
        return *this;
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

    /// get the response as an empty-body response
    /// preserves response metadata and discards the body
    empty_response_t &response_empty();

    /// get the response as a string-body response
    /// reads a file body completely into memory
    /// @param body optional replacement body
    /// @throws std::runtime_error if the file cannot be read or the body is buffer body
    string_response_t &response_string(std::optional<std::string> body = std::nullopt);

    /// get the response as a file-body response
    /// writes a string body to the specified file
    /// reopens an existing file body if a path is provided
    /// @param path optional path to the response body file
    /// @throws std::runtime_error if conversion requires a path or the file cannot be opened or written
    file_response_t &response_file(const std::string &path = "");

    /// get the response as a buffer-body response and its serializer
    /// only converts an empty body because buffer body does not own its memory
    /// creates the serializer on first use
    std::pair<buffer_response_t &, serializer_t &> response_buffer();


    /*
     * request parser variants
     *
     * these methods only convert the parser body type.
     * use brb::async_read to read the request body from the stream.
     */

    /// get the request parser as an empty-body parser
    /// does not read the request body
    request_parser<empty_body> &parser_empty();

    /// get the request parser as a string-body parser
    /// converts a file body by reading its contents into memory
    /// does not read the request body from the stream
    /// @throws std::runtime_error if the parser is a buffer-body parser, a completed file-body parser, or has an unknown state,
    /// or if reading the file fails
    request_parser<string_body> &parser_string();

    /// get the request parser as a file-body parser
    /// opens the file for writing if a path is provided
    /// redirects an existing file-body parser to a new file if a path is provided
    /// does not read the request body from the stream
    /// @param path optional path to the request body file
    /// @throws std::runtime_error if the parser is a string-body or buffer-body parser, has an unknown state, or if opening the
    /// file fails
    request_parser<file_body> &parser_file(const std::string &path = "");

    /// get the request parser as a buffer-body parser
    /// does not read the request body from the stream
    request_parser<buffer_body> &parser_buffer();


    /*
     * header operations
     */

    AcceptHeader accept() const {
        return parse_accept_header(req()[field::accept]);
    }

    bool accepts(std::string_view media_type) const {
        return accept().quality(media_type) > 0;
    }

    AcceptHeader accept_encoding() const {
        return parse_accept_header(req()[field::accept_encoding]);
    }
    bool accepts_encoding(std::string_view encoding) const {
        return accept_encoding().quality(encoding) > 0;
    }

    AcceptHeader accept_language() const {
        return parse_accept_header(req()[field::accept_language]);
    }
    bool accepts_language(std::string_view language) const {
        return accept_language().quality(language) > 0;
    }

    AcceptHeader accept_charset() const {
        return parse_accept_header(req()[field::accept_charset]);
    }
    bool accepts_charset(std::string_view charset) const {
        return accept_charset().quality(charset) > 0;
    }

    AcceptHeader accept_ch() const {
        return parse_accept_header(req()[field::accept_ch]);
    }
    bool accepts_ch(std::string_view ch) const {
        return accept_ch().quality(ch) > 0;
    }

    /// get request chunked transfer encoding
    bool chunked() const {
        return parser_visit([](const auto &p) { return p.get().chunked(); });
    }

    /// set or clear response chunked transfer encoding
    Context &chunked(bool v) {
        std::visit([v](auto &res) { res.chunked(v); }, response);
        return *this;
    }

    /// get parsed request content type
    auto content_type() const {
        return parse_options_header(req()[field::content_type]);
    }

    /// set response content type
    Context &content_type(std::string_view content_type) {
        res().set(field::content_type, content_type);
        return *this;
    }

    /// get request content length, 0 if chunked transfer encoding
    /// please use `c.chunked()` first
    auto content_length() const {
        return parser_visit([](const auto &p) { return p.content_length().value_or(0ul); });
    }

    /// set or unset response content length
    Context &content_length(std::optional<size_t> size) {
        if (size.has_value())
            std::visit([size = *size](auto &r) { r.content_length(size); }, response);
        else
            std::visit([](auto &r) { r.content_length(boost::none); }, response);
        return *this;
    }

    /// get all content encodings
    std::vector<std::string_view> content_encoding() const;

    /// check if the request body is encoded with given encoding
    bool is_encoded(std::string_view encoding) const;

    /// append encoding
    Context &content_encoding(std::string_view encoding);

    /// get all cookies
    auto cookies() const {
        return parse_options_header(req()[field::cookie], true).params;
    }

    /// get cookie value given name
    auto cookie(std::string_view name) const {
        return std::move(cookies()[name]);
    }

    /// set cookie
    Context &set_cookie(const Cookie &cookie) {
        res().set(field::set_cookie, cookie.dump());
        return *this;
    }

    /// get response status
    auto status() const {
        return std::visit([](auto &res) { return res.result(); }, response);
    }

    /// set response status
    Context &status(http::status v) {
        std::visit([v](auto &res) { res.result(v); }, response);
        return *this;
    }

    /// vary a header field, will append existing value
    /// example:
    /// @code
    /// c.content_encoding("br");
    /// c.vary(brb::field::accept_encoding);
    /// @endcode
    Context &vary(field value) {
        return vary(to_string(value));
    }

    Context &vary(std::string_view value);


    /*
     * stream setups
     */

    /// configure the response for server-sent events
    /// sets the content type and enables chunked transfer encoding
    /// returns the response buffer and serializer
    auto sse(std::string_view content_type = "text/event-stream", bool chunked_transfer_encoding = true)
        -> std::pair<buffer_response_t &, serializer_t &> {
        auto [res, ser] = response_buffer();
        res.set(field::content_type, content_type);
        res.chunked(chunked_transfer_encoding);
        return {res, ser};
    }

    /// configure the response for a multipart
    /// sets the content type with the given boundary and enables chunked transfer encoding
    /// returns the response buffer and serializer
    auto multipart(std::string_view boundary, const std::string &multipart_mime = "mixed", bool chunked_transfer_encoding = true)
        -> std::pair<buffer_response_t &, serializer_t &> {
        auto [res, ser] = response_buffer();
        res.set(field::content_type, "multipart/" + multipart_mime + "; boundary=" + std::string(boundary));
        res.chunked(chunked_transfer_encoding);
        return {res, ser};
    }


    /*
     * body readers
     */

    /// read the entire body as a string and return a view of its contents
    auto body_string() -> awaitable<std::string_view>;

    /// read the entire body into a file and return a reference to it
    /// if file body is already open, path is unused
    /// if path is empty, a temporary file with a random name will be created
    auto body_file(const std::string &path = "") -> awaitable<std::reference_wrapper<file>>;

    /// read the body into an output stream
    /// writing to the stream may block
    auto body_stream(std::ostream &body) -> awaitable<void>;

    /// read the next portion of the body into the provided buffer
    /// returns a view of the bytes read and whether more body data remains
    auto body_buffer(buffer_view body) -> awaitable<std::pair<std::string_view, bool>>;


    /*
     * writers
     */

    /// write a chunk of the response body using a streaming serializer.
    ///
    /// the data must remain valid until the asynchronous write completes.
    /// when @p more is true, the response remains open for subsequent chunks;
    /// otherwise, the chunk marks the end of the response body.
    ///
    /// @param data the response body data to write.
    /// @param more whether additional body data will follow.
    ///
    /// @throws boost::system::system_error if the write fails with an error
    /// other than error::need_buffer.
    awaitable<void> write_chunk(std::string_view data, bool more);

    /// write the stored HTTP response to the underlying stream.
    ///
    /// prepares and writes responses using `empty_body`, `string_body`, or
    /// `file_body`. responses using `buffer_body` are not handled by this
    /// function and must be written separately.
    ///
    /// it will be invoked automatically by `brb::Router` after all handlers
    /// have completed. can also be called explicitly to write the response
    /// immediately, bypassing subsequent handlers.
    ///
    /// @throws boost::system::system_error if the asynchronous write fails.
    awaitable<void> write_response();


    /*
     * renderers
     */

    /// render a string as the response body
    awaitable<void> render_string(std::string body, std::string_view content_type);

    /// render an opened file as the response body
    awaitable<void> render_file(brb::file file, std::string_view content_type);

    /// render a file as the response body
    /// if content_type is empty, it will be deduced from the file extension
    awaitable<void> render_file(const std::string &path, std::string_view content_type = "");

    /// render an input stream as the response body
    /// reading from the stream may block; the stream must remain valid until completion
    awaitable<void> render_stream(std::istream &is, std::string_view content_type);

    /// redirect the client to another location.
    awaitable<void> redirect(std::string_view location, http::status status = status::see_other) {
        res().set(brb::field::location, location);
        res().result(status);
        co_await write_response();
    }

    /// render an HTML response.
    awaitable<void> HTML(std::string body, std::string_view content_type = "text/html; charset=utf-8") {
        co_await render_string(std::move(body), content_type);
    }

    /// render a JSON response.
    awaitable<void> JSON(std::string body, std::string_view content_type = "application/json; charset=utf-8") {
        co_await render_string(std::move(body), content_type);
    }

    /// render a Protocol Buffers response.
    awaitable<void> protobuf(std::string body, std::string_view content_type = "application/protobuf") {
        co_await render_string(std::move(body), content_type);
    }

    /// render a MessagePack response.
    awaitable<void> msgpack(std::string body, std::string_view content_type = "application/msgpack") {
        co_await render_string(std::move(body), content_type);
    }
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
        return get<T>(key);
    return std::move(default_value);
}


struct brb::Router {
    std::vector<Handler>                           middleware; ///< handlers executed before route handlers
    std::unordered_map<std::string_view, Router>   children;   ///< child routers indexed by literal path segments
    std::unordered_map<verb, std::vector<Handler>> routes;     ///< route handlers indexed by HTTP method

    struct Wildcard {
        std::string             name;   ///< parameter name
        std::unique_ptr<Router> router; ///< child router matching the parameter segment
    } wildcard;                         ///< child router matching a named path parameter

    /// append middleware handlers to the current router
    Router &use(std::convertible_to<brb::Handler> auto... handlers) {
        (middleware.push_back(std::move(handlers)), ...);
        return *this;
    }

    /// get or create a child router for the specified path pattern
    Router &group(std::string_view pattern);

    /// register handlers for the specified HTTP method and path pattern
    Router &route(verb method, std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        group(pattern).routes[method] = {std::move(handlers)...};
        return *this;
    }

    /// register handlers for any method and specified path pattern
    Router &route(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        group(pattern).routes[verb::unknown] = {std::move(handlers)...};
        return *this;
    }

    /// handle a stream session, returns true if keep alive
    /// @param stream shared TCP stream instance
    /// @param body_limit maximum request body size in bytes; nullopt uses the default limit, negative values disable the limit
    /// @param not_found fallback handler for unmatched routes; empty means no fallback
    /// @throw boost::system::system_error
    auto handle(std::shared_ptr<tcp_stream> stream, std::optional<int64_t> body_limit = {}, Handler not_found = {}) const
        -> awaitable<bool>;

    /// match the request against registered routes and assign the resulting handlers to `c.handlers`
    /// @param c session context; `c.url_path` must be defined
    /// @param not_found fallback handler for unmatched routes
    void match(Context &c, Handler not_found = {}) const;

    /// register handlers for GET requests
    Router &GET(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::get, pattern, std::move(handlers)...);
    }

    /// register handlers for POST requests
    Router &POST(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::post, pattern, std::move(handlers)...);
    }

    /// register handlers for PUT requests
    Router &PUT(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::put, pattern, std::move(handlers)...);
    }

    /// register handlers for DELETE requests
    Router &DELETE(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::delete_, pattern, std::move(handlers)...);
    }

    /// register handlers for PATCH requests
    Router &PATCH(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::patch, pattern, std::move(handlers)...);
    }

    /// register handlers for OPTIONS requests
    Router &OPTIONS(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::options, pattern, std::move(handlers)...);
    }

    /// register handlers for HEAD requests
    Router &HEAD(std::string_view pattern, std::convertible_to<brb::Handler> auto... handlers) {
        return route(verb::head, pattern, std::move(handlers)...);
    }
};

struct brb::Engine : Router {
    explicit Engine(asio::io_context &io)
        : acceptor(io) {}

    explicit Engine(asio::ip::tcp::acceptor acceptor)
        : acceptor(std::move(acceptor)) {}

    /// engine run configuration
    struct run_opts {
        std::string            host                 = {}; // leave empty if the acceptor is already configured
        asio::ip::port_type    port                 = 80;
        int                    backlog              = asio::socket_base::max_listen_connections;
        std::vector<int>       cancellation_signals = {}; // e.g. SIGTERM
        std::optional<int64_t> body_limit           = {};
        Handler                not_found            = Engine::not_found;
    };

    /// run the engine, optionally opening an acceptor using the provided host and port
    /// supports configurable connection backlog, cancellation signals, request body limit, and not-found handler
    auto run(const run_opts &) -> awaitable<void>;

    /// close the acceptor and all managed streams
    void close();

    /// check whether the engine has been stopped
    bool is_stopped() const;

    /// register a tcp connection for the engine to manage
    void add(std::shared_ptr<tcp_stream>);

    /// register a websocket connection for the engine to manage
    void add(std::shared_ptr<ws_stream>);

    /// unregister a tcp connection managed by the engine
    void remove(std::shared_ptr<tcp_stream>);

    /// unregister a websocket connection managed by the engine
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
    struct require_method {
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
