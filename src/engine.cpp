module;

#include <boost/asio.hpp>
#include <boost/asio/experimental/parallel_group.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>

module brb;

auto brb::Engine::handle(std::shared_ptr<tcp_stream> stream, boost::optional<uint64_t> body_limit) const -> awaitable<bool> {
    Context c;
    c.stream     = stream;
    auto &parser = c.parser_empty();
    auto &req    = parser.get().base();

    parser.body_limit(body_limit);
    co_await http::async_read_header(*stream, c.buffer, parser);

    auto &res = c.response_empty();
    res.keep_alive(parser.get().keep_alive());

    const auto url = urls::parse_origin_form(req.target());
    if (!url) {
        res.result(http::status::bad_request);
        co_await http::async_write(*stream, res);
        co_return c.keep_alive();
    }

    c.url      = *url;
    c.url_path = url->path();

    c.match(*this);
    c.handlers.push_back({"", [this](Context &c) -> awaitable<void> { co_await not_found(c); }});

    co_await c.next();
    co_await c.write_response();

    co_return c.keep_alive();
}

auto brb::Engine::run(const run_opts &opts) -> awaitable<void> {
    try {
        const auto address  = asio::ip::make_address(opts.host);
        const auto endpoint = asio::ip::tcp::endpoint(address, opts.port);

        acceptor.open(endpoint.protocol());
        acceptor.set_option(asio::ip::tcp::acceptor::reuse_address(true));
        acceptor.bind(endpoint);
        acceptor.listen(opts.backlog);
    } catch (boost::system::system_error &e) {
        std::cerr << "Failed to run server " << opts.host << ":" << opts.port << ": " << e.code().message() << std::endl;
        exit(1);
    }

    auto io = co_await asio::this_coro::executor;
    if (!opts.cancellation_signals.empty())
        asio::co_spawn(io, async_cancel(opts.cancellation_signals), asio::detached);

    std::cerr << "Server is running on http://" << opts.host << ":" << opts.port << std::endl;

    while (true) {
        auto ec     = beast::error_code();
        auto stream = std::make_shared<tcp_stream>(co_await acceptor.async_accept(asio::redirect_error(ec)));
        if (ec)
            break;

        asio::co_spawn(io, async_work(stream), asio::detached);
    }
}

bool brb::Engine::is_stopped() const {
    auto lock = std::unique_lock<std::mutex>(mtx);
    return stoppped;
}

void brb::Engine::add(std::shared_ptr<tcp_stream> stream) {
    auto lock = std::unique_lock<std::mutex>(mtx);
    streams.push_back(stream);
}

void brb::Engine::add(std::shared_ptr<ws_stream> stream) {
    auto lock = std::unique_lock<std::mutex>(mtx);
    ws_streams.push_back(stream);
}

void brb::Engine::remove(std::shared_ptr<tcp_stream> stream) {
    auto lock = std::unique_lock<std::mutex>(mtx);
    auto it   = std::remove_if(streams.begin(), streams.end(), [&](auto &s) { return s == stream; });
    streams.erase(it, streams.end());
}

void brb::Engine::remove(std::shared_ptr<ws_stream> stream) {
    auto lock = std::unique_lock<std::mutex>(mtx);
    auto it   = std::remove_if(ws_streams.begin(), ws_streams.end(), [&](auto &s) { return s == stream; });
    ws_streams.erase(it, ws_streams.end());
}

auto brb::Engine::async_work(std::shared_ptr<tcp_stream> stream) -> awaitable<void> {
    add(stream);
    defer _ = [&]() { remove(stream); };

    while (true) {
        {
            auto lock = std::unique_lock<std::mutex>(mtx);
            if (stoppped)
                break;
        }

        try {
            bool keep_alive = co_await handle(stream);
            if (!keep_alive)
                break;
        } catch (boost::system::system_error &e) {
            std::ignore = e;
            break;
        }
    }
}

auto brb::Engine::async_cancel(const std::vector<int> &cancellation_signals) -> awaitable<void> {
    asio::signal_set signals(co_await asio::this_coro::executor);
    for (int signal : cancellation_signals)
        signals.add(signal);

    std::ignore = co_await signals.async_wait();
    close();
}

void brb::Engine::close() {
    try {
        acceptor.close();
    } catch (boost::system::system_error &e) {
        std::ignore = e;
    }

    auto lock = std::unique_lock<std::mutex>(mtx);
    stoppped  = true;

    for (auto &s : streams) {
        s->close();
    }
    for (auto &s : ws_streams) {
        boost::system::error_code ec;
        s->close(brb::ws::close_code::normal, ec);
    }
}
