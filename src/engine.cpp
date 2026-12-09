module;

#include <boost/asio.hpp>
#include <boost/asio/experimental/parallel_group.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>

module brb;

auto brb::Engine::run(const run_opts &opts) -> awaitable<void> {
    asio::ip::tcp::endpoint ep;
    try {
        if (!opts.host.empty()) {
            const auto address  = asio::ip::make_address(opts.host);
            const auto endpoint = asio::ip::tcp::endpoint(address, opts.port);

            acceptor.open(endpoint.protocol());
            acceptor.set_option(asio::ip::tcp::acceptor::reuse_address(true));
            acceptor.bind(endpoint);
            acceptor.listen(opts.backlog);
        }

        ep = acceptor.local_endpoint();
    } catch (boost::system::system_error &e) {
        if (ep.address().is_unspecified()) {
            std::cerr << "Failed to run server " << opts.host << ":" << opts.port << ": " << e.code().message() << std::endl;
        } else {
            std::cerr << "Failed to run server " << ep.address().to_string() << ":" << ep.port() << ": " << e.code().message()
                      << std::endl;
        }
        exit(1);
    }

    auto io = co_await asio::this_coro::executor;
    if (!opts.cancellation_signals.empty())
        asio::co_spawn(io, async_cancel(opts.cancellation_signals), asio::detached);

    std::cerr << "Server is running on http://" << ep.address().to_string() << ":" << ep.port() << std::endl;

    while (true) {
        auto ec     = beast::error_code();
        auto stream = std::make_shared<tcp_stream>(co_await acceptor.async_accept(asio::redirect_error(ec)));
        if (ec)
            break;

        asio::co_spawn(io, async_work(stream, opts), asio::detached);
    }
}

bool brb::Engine::is_stopped() const {
    auto lock = std::unique_lock<std::mutex>(mtx);
    return stopped;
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

auto brb::Engine::async_work(std::shared_ptr<tcp_stream> stream, const run_opts &opts) -> awaitable<void> {
    add(stream);
    defer _ = [&]() { remove(stream); };

    while (true) {
        {
            auto lock = std::unique_lock<std::mutex>(mtx);
            if (stopped)
                break;
        }

        try {
            bool keep_alive = co_await handle(stream, opts.body_limit, opts.not_found);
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
    stopped   = true;

    for (auto &s : streams) {
        s->close();
    }
    for (auto &s : ws_streams) {
        boost::system::error_code ec;
        s->close(brb::ws::close_code::normal, ec);
    }
}
