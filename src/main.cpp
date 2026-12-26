#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <iostream>

import brb;
import brb.gzip;
import brb.static_files;
import brb.multipart;
import brb.sse;
import cpx;
import cpx.cli11;

struct Serve {
    std::string                directory;
    std::string                host     = "127.0.0.1";
    boost::asio::ip::port_type port     = 3000;
    uint8_t                    parallel = 1;

    static constexpr std::tuple __field_tags__ = {
        cpx::field<&Serve::directory> = "directory,positional,help=directory path to serve",
        cpx::field<&Serve::host>      = "host,short=H,skipmissing,help=address to bind the server to",
        cpx::field<&Serve::port>      = "port,short=p,skipmissing,help=port to listen on",
        cpx::field<&Serve::parallel>  = "parallel,short=j,skipmissing,help=number of worker threads",
    };
};

struct Version {
    static constexpr std::tuple __field_tags__ = {};
};

struct Args {
    std::optional<Serve>   serve;
    std::optional<Version> version;

    static constexpr std::tuple __field_tags__ = {
        cpx::field<&Args::serve>   = "serve,help=serve options",
        cpx::field<&Args::version> = "version,help=print version",
    };
};

int main(int argc, char **argv) {
    const auto app_desc = "brb: Static file serving";

    const auto args = cpx::cli11::parse<Args>(app_desc, argc, argv);
    if (args.version) {
        std::cout << "brb version " << brb::version() << std::endl;
        return 0;
    }
    if (!args.serve.has_value()) {
        std::cout << cpx::cli11::help<Args>(app_desc, argc, argv) << std::endl;
        return 0;
    }

    const auto &serve = *args.serve;

    boost::asio::io_context io;
    brb::Engine             engine{io};

    const auto static_files = brb::middlewares::static_files{
        .dir               = serve.directory,
        .spa               = true,
        .directory_listing = true,
        .dotfiles          = false,
        .upload            = true,
    };

    engine.use(brb::middlewares::logger{}, brb::middlewares::recover{}, static_files);

    auto &api = engine.group("api");

    api.use(brb::middlewares::gzip{});

    api.GET("/products", [](brb::Context &c) -> brb::awaitable<void> {
        auto &body = c.response_string().body();

        body = "[";
        for (int i = 0; i < 240000; i++) {
            std::string s = std::to_string(i);
            body += R"json({"id": )json" + s + ", " + R"("name": ")" + "item_" + s + R"("},)";
        }
        body.back() = ']';

        co_return;
    });

    api.POST("/echo", [](brb::Context &c) -> brb::awaitable<void> {
        c.response_string().body() = c.parser_string().get().body();
        co_return;
    });

    engine.GET("/stream", [](brb::Context &c) -> brb::awaitable<void> {
        c.sse();
        brb::SSE sse;

        // hello
        sse = brb::SSE{.data = "hello"};
        co_await c.write_chunk(sse.dump(), true);

        // world
        sse = brb::SSE{.data = "world"};
        co_await c.write_chunk(sse.dump(), false);
    });

    engine.GET("/multipart", [](brb::Context &c) -> brb::awaitable<void> {
        const std::string boundary = "boundary";
        c.multipart(boundary);

        brb::multipart::Writer w(boundary, c);
        brb::multipart::Part   part;

        // hello
        part = brb::multipart::value{.type = "inline", .value = "Hello"};
        co_await w.write(part);

        // world
        part = brb::multipart::value{.type = "inline", .value = "World"};
        co_await w.write(part);

        part = brb::multipart::file{.type = "attachment", .path = "README.md"};
        co_await w.write(part, false);
    });

    engine.POST("/multipart", [](brb::Context &c) -> brb::awaitable<void> {
        brb::multipart::Reader r(c);

        auto part = co_await r.get("image");

        auto [type, name, filename] = part.disposition();
        part.body_file(filename);

        co_await c.HTML("ok");
    });

    engine.GET("/istream", [](brb::Context &c) -> brb::awaitable<void> {
        std::cout << "input: ";
        c.chunked(true);
        co_await c.render_stream(std::cin, "text/plain");
    });

    const auto run_opts = brb::Engine::run_opts{
        .host                 = serve.host,
        .port                 = serve.port,
        .cancellation_signals = {SIGINT, SIGTERM},
    };
    boost::asio::co_spawn(io, engine.run(run_opts), boost::asio::detached);

    std::vector<std::thread> ts;
    ts.reserve(serve.parallel);
    for (uint8_t i = 0; i < serve.parallel; ++i)
        ts.emplace_back([&]() { io.run(); });

    for (uint8_t i = 0; i < serve.parallel; ++i)
        ts[i].join();

    return 0;
}
