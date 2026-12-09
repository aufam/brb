#include <gtest/gtest.h>
#include <boost/asio.hpp>
#include <boost/beast.hpp>

import brb;
import brb.multipart;

TEST(multipart, size) {
    const std::string boundary = "boundary";

    std::vector<brb::multipart::Part> parts;

    brb::multipart::Part part = brb::multipart::form_value{.name = "name", .value = "value"};
    EXPECT_EQ(part.size(boundary), part.dump(boundary).size());

    auto dumped   = part.dump(boundary);
    auto expected = "--boundary\r\n"
                    "Content-Disposition: form-data; name=\"name\"\r\n"
                    "Content-Type: text/plain; charset=utf-8\r\n"
                    "\r\n"
                    "value\r\n";
    EXPECT_EQ(dumped, expected);

    parts.push_back(std::move(part));

    part   = brb::multipart::form_file{.path = "tests/test.md"};
    dumped = part.dump(boundary);
    EXPECT_EQ(part.size(boundary), dumped.size());

    expected = "--boundary\r\n"
               "Content-Disposition: form-data; filename=\"test.md\"\r\n"
               "Content-Type: text/markdown\r\n"
               "\r\n"
               "Hello world!\n\r\n";
    EXPECT_EQ(dumped, expected);

    parts.push_back(std::move(part));

    EXPECT_EQ(brb::multipart::size(boundary, parts), brb::multipart::dump(boundary, parts).size());
}

TEST(multipart, form_data) {
    brb::asio::io_context io;

    brb::tcp::acceptor acceptor{
        io, brb::tcp::endpoint{brb::asio::ip::address_v4::loopback(), 0}
    };

    auto client = std::make_shared<brb::tcp_stream>(io);
    client->connect(acceptor.local_endpoint());

    auto server = std::make_shared<brb::tcp_stream>(io);
    acceptor.accept(server->socket());

    bool server_finish = false, client_finish = false;

    brb::Router r;
    r.route(brb::verb::post, "/multipart", [&](brb::Context &c) -> brb::awaitable<void> {
        brb::multipart::Reader reader(c);

        brb::multipart::Part part;
        part = *co_await reader.next();

        auto [name, params, _] = brb::parse_options_header(part.headers[brb::field::content_disposition]);

        EXPECT_EQ(name, "form-data");
        EXPECT_EQ(params["name"], "note");
        EXPECT_EQ(params["filename"], "note.md");
        EXPECT_TRUE(std::holds_alternative<brb::file>(part.body));

        auto &file = std::get<brb::file>(part.body);

        char body[16] = {};

        boost::system::error_code ec;
        file.read(body, 16, ec);
        EXPECT_STREQ(body, "Hello world");

        {
            auto part = *co_await reader.next();

            auto [name, params, _] = brb::parse_options_header(part.headers[brb::field::content_disposition]);

            EXPECT_EQ(name, "form-data");
            EXPECT_EQ(params["name"], "hello");
            EXPECT_TRUE(std::holds_alternative<std::string>(part.body));
            EXPECT_EQ(std::get<std::string>(part.body), "world");
        }

        auto none = co_await reader.next();
        EXPECT_EQ(none, std::nullopt);

        server_finish = true;
    });

    auto handle = [&](std::shared_ptr<brb::tcp_stream> client) -> brb::awaitable<void> {
        brb::request<brb::buffer_body> req;
        req.method(brb::verb::post);
        req.target("/multipart");
        req.version(11);
        req.set(brb::field::content_type, "multipart/form-data; boundary=boundary");
        req.chunked(true);

        brb::serializer<true, brb::buffer_body> serializer(req);

        brb::multipart::Writer w("boundary", *client, req, serializer);

        brb::multipart::Part p;
        p.headers.set(brb::field::content_disposition, "form-data; name=\"note\"; filename=\"note.md\"");
        p.headers.set(brb::field::content_type, "text/plain");
        p.body = "Hello world";
        co_await w.write(p);

        p.headers = {};
        p.headers.set(brb::field::content_disposition, "form-data; name=\"hello\"");
        p.headers.set(brb::field::content_type, "text/plain");
        p.body = "world";
        co_await w.write(p);

        co_await w.finish();

        client_finish = true;
    };

    brb::asio::co_spawn(io, handle(client), brb::asio::detached);
    brb::asio::co_spawn(io, r.handle(server), brb::asio::detached);
    io.run();

    EXPECT_TRUE(server_finish);
    EXPECT_TRUE(client_finish);
}
