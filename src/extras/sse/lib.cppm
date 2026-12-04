module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

export module brb.sse;
import brb;

export namespace brb {
    struct SSE {
        std::string                              event = "";
        std::string                              data  = "";
        std::string                              id    = "";
        std::optional<std::chrono::milliseconds> retry = std::nullopt;

        std::string dump() const;
    };

    class SSEParser {
    public:
        template <bool isRequest>
        SSEParser(tcp_stream &stream, flat_buffer &flat_buffer, parser<isRequest, buffer_body> &parser)
            : stream(&stream)
            , flat_buffer(flat_buffer) {
            if constexpr (isRequest) {
                req_parser = &parser;
            } else {
                res_parser = &parser;
            }
        }

        template <bool isRequest>
        SSEParser(asio::ssl::stream<tcp_stream> &ssl_stream, flat_buffer &flat_buffer, parser<isRequest, buffer_body> &parser)
            : ssl_stream(&ssl_stream)
            , flat_buffer(flat_buffer) {
            if constexpr (isRequest) {
                req_parser = &parser;
            } else {
                res_parser = &parser;
            }
        }

        explicit SSEParser(Context &c)
            : stream(c.stream.get())
            , flat_buffer(c.buffer)
            , req_parser(&c.parser_buffer()) {}

        // parsed part or error if not empty
        awaitable<SSE> get();

        bool is_done() const;

    private:
        tcp_stream                    *stream     = nullptr;
        asio::ssl::stream<tcp_stream> *ssl_stream = nullptr;
        flat_buffer                   &flat_buffer;
        request_parser<buffer_body>   *req_parser = nullptr;
        response_parser<buffer_body>  *res_parser = nullptr;

        std::string buffer;
        SSE         sse;
        bool        sse_has_data = false;
    };
} // namespace brb
