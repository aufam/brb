module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <filesystem>

module brb;

auto brb::Context::write_chunk(std::string_view data, bool more) -> awaitable<void> {
    auto [res, ser] = response_buffer();

    res.body().data = const_cast<char *>(data.data());
    res.body().size = data.size();
    res.body().more = more;

    beast::error_code ec;
    co_await async_write(*stream, ser, asio::redirect_error(ec));
    if (ec && ec != error::need_buffer)
        throw boost::system::system_error(ec);
}

auto brb::Context::write_response() -> awaitable<void> {
    if (aborted)
        co_return;

    if (auto *p = std::get_if<empty_response_t>(&response)) {
        p->prepare_payload();
        co_await async_write(*stream, *p);
        aborted = true;
    } else if (auto *p = std::get_if<string_response_t>(&response)) {
        p->prepare_payload();
        co_await async_write(*stream, *p);
        aborted = true;
    } else if (auto *p = std::get_if<file_response_t>(&response)) {
        p->prepare_payload();
        co_await async_write(*stream, *p);
        aborted = true;
    } else if (std::get_if<buffer_response_t>(&response)) {
        // do nothing
    }
}

auto brb::Context::render_stream(std::istream &is, std::string_view content_type) -> awaitable<void> {
    auto [res, ser] = response_buffer();
    res.set(field::content_type, content_type);

    char buffer[8192];

    while (true) {
        is.read(buffer, sizeof(buffer));

        auto len = is.gcount();
        auto ec  = boost::system::error_code();

        if (is.bad() || (is.fail() && !is.eof()))
            throw std::runtime_error("failed to read stream");

        const bool last = is.eof();

        res.body().data = len > 0 ? buffer : nullptr;
        res.body().size = len;
        res.body().more = !last;

        co_await async_write(*stream, ser, asio::redirect_error(ec));

        if (ec && ec != http::error::need_buffer)
            throw boost::system::system_error(ec);

        if (last)
            break;
    }
}

/// render a string as the response body.
auto brb::Context::render_string(std::string body, std::string_view content_type) -> awaitable<void> {
    auto &res = response_string();
    res.set(field::content_type, content_type);
    res.body() = std::move(body);
    co_await write_response();
}

/// render an opened file as the response body.
auto brb::Context::render_file(file file, std::string_view content_type) -> awaitable<void> {
    auto &res = response_file();
    res.set(field::content_type, content_type);

    beast::error_code ec;
    res.body().reset(std::move(file), ec);
    if (ec)
        throw boost::system::system_error(ec);

    co_await write_response();
}

auto brb::Context::render_file(const std::string &path, std::string_view content_type) -> awaitable<void> {
    auto &res = response_file(path);
    if (content_type.empty()) {
        auto ext = std::filesystem::path(path).extension().string();
        res.set(field::content_type, mime_type(ext));
    } else {
        res.set(field::content_type, content_type);
    }
    co_await write_response();
}
