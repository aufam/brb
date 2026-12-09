module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

module brb.sse;

std::string brb::SSE::dump() const {
    if (event.empty() && data.empty())
        return {};

    std::string out;
    out.reserve(6 + id.size() + 9 + event.size() + 8 + data.size() + 9 + 8 + 2);

    if (!id.empty())
        out += "id: " + id + "\r\n";

    if (!event.empty())
        out += "event: " + event + "\r\n";

    if (!data.empty()) {
        std::size_t pos = 0;
        while (true) {
            const auto end = data.find('\n', pos);
            out += "data: ";
            out.append(data, pos, end == std::string::npos ? end : end - pos);
            out += "\r\n";

            if (end == std::string::npos)
                break;

            pos = end + 1;
        }
    }

    if (retry.has_value())
        out += "retry: " + std::to_string(retry->count()) + "\r\n";

    out += "\r\n";

    return out;
}

void brb::SSEFeeder::feed(std::string_view input) {
    buffer.append(input);

    for (;;) {
        const auto pos = buffer.find('\n');

        if (pos == std::string::npos)
            return;

        // Remove the processed line from the buffer.
        std::string line_ = buffer.substr(0, pos);
        buffer.erase(0, pos + 1);

        std::string_view line = line_;

        // Handle CRLF.
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);

        // An empty line terminates an event.
        if (line.empty()) {
            if (sse.data.empty()) {
                // TODO: Events without a data field are discarded?
                // sse   = {};
                // state = State::empty;
                // continue;
            } else {
                // Remove the trailing newline added by the last data field.
                sse.data.pop_back();
            }

            state = State::ready; // must call consume after this
            return;
        }

        // Ignore comments.
        if (line.front() == ':')
            continue;

        auto colon = line.find(':');

        std::string_view field = line.substr(0, colon);
        std::string_view value;

        if (colon != std::string_view::npos) {
            value = line.substr(colon + 1);

            // Remove exactly one leading space.
            if (!value.empty() && value.front() == ' ')
                value.remove_prefix(1);
        }

        if (field == "data") {
            sse.data.append(value);
            sse.data.push_back('\n');
        } else if (field == "event") {
            sse.event = value;
        } else if (field == "id") {
            if (value.find('\0') == std::string_view::npos)
                sse.id = value;
        } else if (field == "retry") {
            // Parse only if entirely decimal.
            uint64_t retry = 0;

            if (!value.empty()) {
                bool valid = true;

                for (char c : value) {
                    if (c < '0' || c > '9') {
                        valid = false;
                        break;
                    }

                    retry = retry * 10 + static_cast<unsigned>(c - '0');
                }

                if (valid)
                    sse.retry = std::chrono::milliseconds(retry);
            }
        } else {
            continue;
        }

        state = State::in_progress;
    }
}

auto brb::SSEFeeder::consume() -> SSE {
    auto ret = std::exchange(sse, {});
    state    = State::empty;
    feed("");

    return ret;
}
