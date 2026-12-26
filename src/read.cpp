module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/uuid.hpp>
#include <filesystem>

module brb;

auto brb::Context::body_string() -> awaitable<std::string_view> {
    auto &parser = parser_string();
    if (!parser.is_done())
        co_await async_read(*stream, buffer, parser);
    co_return parser.get().body();
}

auto brb::Context::body_file(const std::string &path) -> awaitable<std::reference_wrapper<file>> {
    auto &parser = parser_file();
    auto &body   = parser.get().body();

    if (!parser.is_done())
        co_return body.file();

    if (!body.is_open()) {
        auto filepath = path;

        if (filepath.empty()) {
            auto dir = std::filesystem::temp_directory_path() / "brb";
            std::filesystem::create_directories(dir);

            filepath = (dir / boost::uuids::to_string(boost::uuids::random_generator{}())).string();
        }

        beast::error_code ec;
        body.open(filepath.c_str(), file_mode::write, ec);

        if (ec)
            throw beast::system_error(ec);
    }

    co_await async_read(*stream, buffer, parser);
    co_return body.file();
}

auto brb::Context::body_stream(std::ostream &body) -> awaitable<void> {
    char buffer[8192];

    while (true) {
        auto [data, more] = co_await body_buffer({.data = buffer, .size = sizeof(buffer)});

        if (!data.empty()) {
            body.write(data.data(), data.size());

            if (!body)
                throw std::runtime_error("failed to write body");
        }

        if (!more)
            break;
    }
}

auto brb::Context::body_buffer(buffer_view body) -> awaitable<std::pair<std::string_view, bool>> {
    auto &parser = parser_buffer();

    if (parser.is_done())
        co_return std::pair{std::string_view{}, false};

    parser.get().body() = body;

    boost::system::error_code ec;
    co_await async_read_some(*this->stream, this->buffer, parser, asio::redirect_error(ec));
    if (ec && ec != http::error::need_buffer)
        throw boost::system::system_error(ec);

    size_t len = body.size - parser.get().body().size;
    co_return std::pair{
        std::string_view{static_cast<const char *>(body.data), len},
        !parser.is_done()
    };
}
