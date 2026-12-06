module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>

module brb.sse;

void brb::SSEFeeder::feed(std::string_view input) {
    buffer.append(input);

    for (;;) {
        auto pos = buffer.find('\n');

        if (pos == std::string::npos)
            return;

        std::string_view line(buffer.data(), pos);

        // Handle CRLF.
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);

        // Remove the processed line from the buffer.
        buffer.erase(0, pos + 1);

        // An empty line terminates an event.
        if (line.empty()) {
            if (!sse.data.empty()) {
                // Remove the trailing newline added by the last data field.
                sse.data.pop_back();
                state = State::ready;
                return;
            }

            // Events without a data field are discarded.
            sse   = {};
            state = State::empty;
            continue;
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
            state = State::in_progress;
        } else if (field == "event") {
            sse.event = value;
            state     = State::in_progress;
        } else if (field == "id") {
            if (value.find('\0') == std::string_view::npos)
                sse.id = value;

            state = State::in_progress;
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

            state = State::in_progress;
        }
    }
}

auto brb::SSEFeeder::consume() -> SSE {
    feed({});
    return std::exchange(sse, {});
}
