module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

module brb;

auto brb::Context::next() -> awaitable<void> {
    if (aborted || idx >= handlers.size())
        co_return;

    const auto mp = matched_path;

    auto [path, fn] = handlers[idx++];
    defer _         = [&]() { matched_path = mp; };

    matched_path = path;
    co_await fn(*this);
}
