module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

module brb;

auto brb::Engine::not_found(Context &c) -> awaitable<void> {
    co_await c.status(status::not_found).HTML("404 Not Found");
}
