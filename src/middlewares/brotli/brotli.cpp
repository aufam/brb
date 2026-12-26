module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <brotli/decode.h>
#include <brotli/encode.h>

module brb.brotli;

void brb::brotli::compress(std::string &body) {
    if (body.empty())
        return;

    const auto max_size = BrotliEncoderMaxCompressedSize(body.size());

    if (max_size == 0)
        throw std::runtime_error("brotli: failed to calculate compressed size");

    std::string output(max_size, '\0');
    size_t      encoded_size = max_size;

    const auto result = BrotliEncoderCompress(
        BROTLI_DEFAULT_QUALITY,
        BROTLI_DEFAULT_WINDOW,
        BROTLI_DEFAULT_MODE,
        body.size(),
        reinterpret_cast<const uint8_t *>(body.data()),
        &encoded_size,
        reinterpret_cast<uint8_t *>(output.data())
    );

    if (result != BROTLI_TRUE)
        throw std::runtime_error("brotli: compression failed");

    output.resize(encoded_size);
    body = std::move(output);
}

void brb::brotli::decompress(std::string &body) {
    if (body.empty())
        return;

    size_t      decoded_size = body.size() * 4;
    std::string output(decoded_size, '\0');

    auto result = BrotliDecoderDecompress(
        body.size(), reinterpret_cast<const uint8_t *>(body.data()), &decoded_size, reinterpret_cast<uint8_t *>(output.data())
    );

    while (result == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
        output.resize(output.size() * 2);
        decoded_size = output.size();

        result = BrotliDecoderDecompress(
            body.size(), reinterpret_cast<const uint8_t *>(body.data()), &decoded_size, reinterpret_cast<uint8_t *>(output.data())
        );
    }

    if (result != BROTLI_DECODER_RESULT_SUCCESS)
        throw std::runtime_error("brotli: decompression failed");

    output.resize(decoded_size);
    body = std::move(output);
}

brb::awaitable<void> brb::middlewares::brotli::operator()(Context &c) const {
    if (c.is_encoded("br")) {
        auto &parser = c.parser_string();
        if (!parser.is_done())
            co_await async_read(*c.stream, c.buffer, parser);

        brb::brotli::decompress(parser.get().body());
    }

    co_await c.next();

    if (c.res()[field::content_encoding] != "")
        co_return;

    if (!c.accepts_encoding("br"))
        co_return;

    auto &res = c.response_string();

    // Avoid wasting CPU/memory for tiny responses.
    if (res.body().size() < min_size)
        co_return;

    brb::brotli::compress(res.body());

    res.set(field::content_encoding, "br");
    c.vary(field::accept_encoding);
}
