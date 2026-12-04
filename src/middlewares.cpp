module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>
#include <filesystem>

module brb;
namespace fs = std::filesystem;

auto brb::middlewares::request_reader::operator()(Context &c) const -> awaitable<void> {
    if (string_body) {
        auto &parser = c.parser_string();
        if (!parser.is_done())
            co_await async_read(*c.stream, c.buffer, parser);

        co_await c.next();
    }

    else if (file_body) {
        fs::path dir = fs::temp_directory_path();
        auto     id  = std::chrono::steady_clock::now().time_since_epoch().count();
        fs::path tmp = dir / ("brb_temp_" + std::to_string(id) + ".tmp");
        defer    _   = [&]() { fs::remove(tmp); };

        const auto tmp_str = tmp.string();

        auto &parser = c.parser_file(tmp_str);
        if (!parser.is_done())
            co_await async_read(*c.stream, c.buffer, parser);

        co_await c.next();
    }
}

auto brb::middlewares::require_method::operator()(Context &c) const -> awaitable<void> {
    if (c.req().method() == method) {
        co_await c.next();
        co_return;
    }

    c.res().result(status::method_not_allowed);
    if (on_not_allowed) {
        co_await on_not_allowed(c);
    }

    co_await c.write_response();
}

auto brb::middlewares::require_content_type::operator()(Context &c) const -> awaitable<void> {
    auto ct = c.req()[field::content_type];
    bool ok = false;
    for (auto &content_type : content_types) {
        if (ct.starts_with(content_type)) {
            ok = true;
            break;
        }
    }

    if (ok) {
        co_await c.next();
        co_return;
    }

    c.res().result(status::unsupported_media_type);

    if (on_unsupported) {
        co_await on_unsupported(c);
    }

    co_await c.write_response();
}

void brb::middlewares::logger::log(Context &c, std::string_view msg) const {
    const auto ep = c.stream->socket().remote_endpoint();
    std::cerr << "[" << ep.address().to_string() << ":" << ep.port() << "] " << msg << std::endl;
}

auto brb::middlewares::logger::operator()(Context &c) const -> awaitable<void> {
    const auto &req = c.req();
    log(c, std::string(req.method_string()) + " " + std::string(req.target()));

    using clock      = std::chrono::steady_clock;
    const auto start = clock::now();

    co_await c.next();

    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - start).count();

    const auto &res = c.res();
    log(c, std::to_string(res.result_int()) + " " + std::string(res.reason()) + " (" + std::to_string(elapsed) + "ms)");
}

auto brb::middlewares::recover::operator()(Context &c) const -> awaitable<void> {
    try {
        co_await c.next();
    } catch (std::invalid_argument &e) {
        c.res().result(status::bad_request);
        c.res().reason(e.what());
    } catch (boost::system::system_error &e) {
        c.res().result(status::internal_server_error);
        c.res().reason(e.code().message());
    } catch (std::exception &e) {
        c.res().result(status::internal_server_error);
        std::cerr << "recover: " << e.what() << std::endl;
    } catch (...) {
        c.res().result(status::internal_server_error);
        std::cerr << "recover: " << "unknown error" << std::endl;
    }
}

auto brb::middlewares::timeout::operator()(Context &c) const -> awaitable<void> {
    auto io = co_await boost::asio::this_coro::executor;

    asio::steady_timer timer(io);
    timer.expires_after(duration);

    asio::co_spawn(
        io,
        [&]() -> awaitable<void> {
            boost::system::error_code ec;
            co_await timer.async_wait(asio::redirect_error(ec));
            if (ec)
                co_return;

            c.keep_alive(false);
            c.stream->close();
        }(),
        asio::detached
    );

    co_await c.next();
    timer.cancel();
}

auto brb::middlewares::cors::operator()(Context &c) const -> awaitable<void> {
    auto &req = c.req();
    auto &res = c.res();

    auto origin = req[field::origin];

    // Not a CORS request.
    if (origin.empty()) {
        co_await c.next();
        co_return;
    }

    if (!allowed_origin(origin)) {
        co_await c.next();
        co_return;
    }

    if (!credentials && std::find(origins.begin(), origins.end(), "*") != origins.end())
        res.set(field::access_control_allow_origin, "*");
    else
        res.set(field::access_control_allow_origin, origin);
    c.vary(field::origin);

    if (credentials)
        res.set(field::access_control_allow_credentials, "true");

    const auto requested_method  = string_to_verb(req[field::access_control_request_method]);
    const auto requested_headers = req[field::access_control_request_headers];

    // Preflight
    if (req.method() == verb::options && requested_method != verb::unknown) {
        if (!allowed_method(requested_method)) {
            res.result(status::forbidden);
            co_await c.write_response();
            co_return;
        }

        ParsedOptionsHeader p;
        do {
            p = parse_options_header(requested_headers);
            if (!p.value.empty() && !allowed_header(p.value)) {
                res.result(status::forbidden);
                co_await c.write_response();
                co_return;
            }
        } while (!p.next.empty());

        if (!methods.empty()) {
            std::string value;

            for (auto method : methods) {
                if (!value.empty())
                    value += ", ";

                value += to_string(method);
            }

            res.set(field::access_control_allow_methods, value);
        }

        if (!headers.empty()) {
            std::string value;

            for (auto header : headers) {
                if (!value.empty())
                    value += ", ";

                value += to_string(header);
            }

            res.set(field::access_control_allow_headers, value);
        }

        if (max_age.count() > 0) {
            res.set(field::access_control_max_age, std::to_string(max_age.count()));
        }

        res.result(status::no_content);
        co_await c.write_response();
        co_return;
    }

    co_await c.next();
}
