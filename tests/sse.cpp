#include <gtest/gtest.h>
#include <boost/asio.hpp>
#include <boost/beast.hpp>

import brb;
import brb.sse;

TEST(sse_dump, empty_returns_empty) {
    brb::SSE sse;
    EXPECT_EQ(sse.dump(), "");
}

TEST(sse_dump, only_id) {
    brb::SSE sse;
    sse.id = "1";
    EXPECT_EQ(sse.dump(), "");
}

TEST(sse_dump, only_event) {
    brb::SSE sse;
    sse.event = "message";
    EXPECT_EQ(sse.dump(), "event: message\r\n\r\n");
}

TEST(sse_dump, only_data) {
    brb::SSE sse;
    sse.data = "hello";
    EXPECT_EQ(sse.dump(), "data: hello\r\n\r\n");
}

TEST(sse_dump, only_retry) {
    brb::SSE sse;
    sse.retry = std::chrono::milliseconds(1000);
    EXPECT_EQ(sse.dump(), "");
}

TEST(sse_dump, all_fields) {
    brb::SSE sse;
    sse.id    = "1";
    sse.event = "message";
    sse.data  = "hello";
    sse.retry = std::chrono::milliseconds(1000);
    EXPECT_EQ(
        sse.dump(),
        "id: 1\r\n"
        "event: message\r\n"
        "data: hello\r\n"
        "retry: 1000\r\n\r\n"
    );
}

TEST(sse_dump, data_with_trailing_newline) {
    brb::SSE sse;
    sse.data = "hello\n";
    EXPECT_EQ(sse.dump(), "data: hello\r\ndata: \r\n\r\n");
}

TEST(sse_dump, data_multiple_lines) {
    brb::SSE sse;
    sse.data = "line1\nline2";
    EXPECT_EQ(
        sse.dump(),
        "data: line1\r\n"
        "data: line2\r\n\r\n"
    );
}

TEST(sse, stream) {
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
    r.GET("/sse", [&](brb::Context &c) -> brb::awaitable<void> {
        c.set_event_stream();
        brb::SSEReader reader(c);

        brb::SSE sse;
        sse.data = "hello";
        co_await c.write_chunk(sse.dump(), true);

        sse.event = "multiline";
        sse.data  = "hello\nworld";
        co_await c.write_chunk(sse.dump(), false);

        server_finish = true;
    });

    auto handle = [&](std::shared_ptr<brb::tcp_stream> client) -> brb::awaitable<void> {
        brb::request<brb::empty_body> req;
        req.method(brb::verb::get);
        req.target("/sse");
        req.version(11);

        req.prepare_payload();
        co_await brb::async_write(*client, req);

        brb::response<brb::buffer_body>      res;
        brb::parser<false, brb::buffer_body> parser(res);
        brb::flat_buffer                     buffer;
        co_await brb::async_read_header(*client, buffer, parser);

        brb::SSEReader reader(*client, buffer, parser);

        auto sse = *co_await reader.next();

        EXPECT_EQ(sse.event, "");
        EXPECT_EQ(sse.data, "hello");

        sse = *co_await reader.next();
        EXPECT_EQ(sse.event, "multiline");
        EXPECT_EQ(sse.data, "hello\nworld");

        auto none = co_await reader.next();
        EXPECT_EQ(none, std::nullopt);

        client_finish = true;
    };

    brb::asio::co_spawn(io, handle(client), brb::asio::detached);
    brb::asio::co_spawn(io, r.handle(server), brb::asio::detached);
    io.run();

    EXPECT_TRUE(server_finish);
    EXPECT_TRUE(client_finish);
}
