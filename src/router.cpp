module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>

module brb;

auto brb::Router::group(std::string_view pattern) -> Router & {
    PathCursor path(pattern);
    auto       segment = path.next_segment();

    if (!segment.has_value()) {
        return *this;
    }

    if (auto &s = *segment; s.starts_with(':')) {
        wildcard.name = s;

        if (!wildcard.router)
            wildcard.router = std::make_unique<Router>();

        return wildcard.router->group(path.remaining());
    } else {
        auto &child = children[s];
        return child.group(path.remaining());
    }
}

auto brb::Router::handle(std::shared_ptr<tcp_stream> stream, std::optional<int64_t> body_limit, Handler not_found) const
    -> awaitable<bool> {
    Context c;
    c.stream     = stream;
    auto &parser = c.parser_empty();
    auto &req    = parser.get().base();

    if (auto &limit = body_limit; limit.has_value() && *limit >= 0)
        parser.body_limit(static_cast<uint64_t>(*limit));
    else if (limit.has_value() && *limit < 0)
        parser.body_limit(boost::none);
    co_await async_read_header(*stream, c.buffer, parser);

    auto &res = c.response_empty();
    res.keep_alive(parser.get().keep_alive());

    const auto url = urls::parse_origin_form(req.target());
    if (!url) {
        res.result(status::bad_request);
        co_await async_write(*stream, res);
        co_return c.keep_alive();
    }

    c.url      = *url;
    c.url_path = url->path();

    match(c, not_found);

    co_await c.next();
    co_await c.write_response();

    co_return c.keep_alive();
}

void brb::Router::match(Context &c, Handler not_found) const {
    PathCursor    cursor(c.url_path);
    const Router *node = this;

    bool has_not_found = (bool)not_found;
    while (true) {
        c.handlers.reserve(c.handlers.size() + node->middleware.size() + has_not_found);
        for (auto &h : node->middleware)
            c.handlers.push_back({cursor.consumed(), h});

        auto segment = cursor.next_segment();
        if (!segment.has_value()) {
            if (auto it = node->routes.find(c.req().method()); it != node->routes.end()) {
                c.handlers.reserve(c.handlers.size() + it->second.size());
                for (auto &h : it->second)
                    c.handlers.push_back({cursor.consumed(), h});
            } else if (auto it = node->routes.find(verb::unknown); it != node->routes.end()) {
                c.handlers.reserve(c.handlers.size() + it->second.size());
                for (auto &h : it->second)
                    c.handlers.push_back({cursor.consumed(), h});
            }
            break;
        }

        if (auto it = node->children.find(*segment); it != node->children.end()) {
            node = &it->second;
            continue;
        }

        if (auto &w = node->wildcard.router) {
            c.set(node->wildcard.name, *segment);
            node = w.get();
            continue;
        }

        break;
    }

    if (has_not_found)
        c.handlers.push_back({c.url_path, std::move(not_found)});
}
