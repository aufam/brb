module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/uuid.hpp>
#include <filesystem>

module brb.multipart;


struct BodyAppend {
    const char *data;
    size_t      len;
    bool        ready = false;

    void operator()(std::string &body) {
        body.append(data, len);
    }

    void operator()(brb::file &body) {
        boost::beast::error_code ec;
        body.write(data, len, ec);

        if (ec)
            throw boost::beast::system_error(ec);

        if (!ready)
            return;

        body.seek(0, ec);
        if (ec)
            throw boost::beast::system_error(ec);
    }
};

struct BodyRead {
    std::string &out;

    void operator()(const std::string &body) {
        out += body;
    }

    void operator()(const brb::file &body) {
        boost::beast::error_code ec;

        std::string temp;
        temp.resize(body.size(ec));
        if (ec)
            throw boost::beast::system_error(ec);

        body.read(temp.data(), temp.size(), ec);
        if (ec)
            throw boost::beast::system_error(ec);

        out += temp;
    }
};

struct BodyLen {
    size_t operator()(const std::string &body) {
        return body.size();
    }

    size_t operator()(const brb::file &body) {
        boost::beast::error_code ec;

        auto ret = body.size(ec);
        if (ec)
            throw boost::beast::system_error(ec);

        return ret;
    }
};

struct BodyToString {
    std::string operator()(std::string &body) {
        return std::move(body);
    }

    std::string operator()(brb::file &body) {
        boost::beast::error_code ec;

        std::string temp;
        temp.resize(body.size(ec));
        if (ec)
            throw boost::beast::system_error(ec);

        body.read(temp.data(), temp.size(), ec);
        if (ec)
            throw boost::beast::system_error(ec);

        return temp;
    }
};

struct BodyToFile {
    const std::string &file_path;

    brb::file operator()(std::string &body) {
        auto [file, ec] = std::pair<brb::file, boost::system::error_code>{};
        file.open(file_path.data(), boost::beast::file_mode::write, ec);
        if (ec)
            throw boost::system::system_error(ec);

        file.write(body.data(), body.size(), ec);
        if (ec)
            throw boost::system::system_error(ec);

        return std::move(file);
    }

    brb::file operator()(brb::file &body) {
        auto [file, ec] = std::pair<brb::file, boost::system::error_code>{};
        file.open(file_path.data(), boost::beast::file_mode::write, ec);
        if (ec)
            throw boost::system::system_error(ec);

        size_t total = body.size(ec);
        if (ec)
            throw boost::system::system_error(ec);

        char buffer[8192];

        while (total > 0) {
            size_t len = body.read(buffer, std::min(sizeof(buffer), total), ec);
            if (ec)
                throw boost::system::system_error(ec);

            file.write(buffer, len, ec);
            if (ec)
                throw boost::system::system_error(ec);

            if (len >= total)
                break;

            total -= len;
        }

        return std::move(file);
    }
};

void brb::multipart::Feeder::feed(std::string_view input) {
    buffer.append(input);
    std::string filename;

    const std::string initial = "--" + boundary;
    const std::string marker  = "\n--" + boundary;

    for (;;) {
        // --------------------------------------------------------
        // Initial boundary.
        // --------------------------------------------------------
        if (state == State::boundary) {
            if (buffer.size() < initial.size()) {
                if (initial.compare(0, buffer.size(), buffer) != 0)
                    throw std::invalid_argument("Invalid initial multipart boundary: " + buffer);

                return;
            }

            if (buffer.compare(0, initial.size(), initial) != 0)
                throw std::invalid_argument("Invalid initial multipart boundary: " + buffer.substr(0, initial.size()));

            buffer.erase(0, initial.size());

            // The boundary is consumed, so we must not stay in this
            // state or the next call would look for it again.
            state = State::suffix;
        }

        // --------------------------------------------------------
        // Suffix after the initial boundary: "--", CRLF or LF.
        // --------------------------------------------------------
        if (state == State::suffix) {
            if (buffer.empty())
                return;

            if (buffer[0] == '-') {
                if (buffer.size() < 2)
                    return;

                if (buffer[1] != '-')
                    throw std::invalid_argument("Invalid closing multipart boundary: expect '--' got '" + buffer + "'");

                state = State::done;
                buffer.clear();
                return;
            }

            if (buffer[0] == '\n') {
                buffer.erase(0, 1);
            } else if (buffer[0] == '\r') {
                if (buffer.size() < 2)
                    return;

                if (buffer[1] != '\n')
                    throw std::invalid_argument("Invalid multipart boundary suffix, expect \\r\\n");

                buffer.erase(0, 2);
            } else {
                throw std::invalid_argument("Invalid multipart boundary suffix, expect \\r\\n");
            }

            state = State::headers;
        }

        // --------------------------------------------------------
        // Part headers.
        // --------------------------------------------------------
        if (state == State::headers) {
            if (buffer.empty())
                return;

            if (buffer[0] == '\n') {
                // Part with no headers.
                buffer.erase(0, 1);
                state = State::body;
            } else if (buffer[0] == '\r' && buffer.size() < 2) {
                return;
            } else if (buffer.starts_with("\r\n")) {
                // Part with no headers.
                buffer.erase(0, 2);
                state = State::body;
            } else {
                auto        header_end     = buffer.find("\r\n\r\n");
                std::size_t separator_size = 4;

                const auto lf_end = buffer.find("\n\n");

                if (lf_end != std::string::npos && (header_end == std::string::npos || lf_end < header_end)) {
                    header_end     = lf_end;
                    separator_size = 2;
                }

                if (header_end == std::string::npos)
                    return;

                std::string_view headers{buffer.data(), header_end};

                std::size_t pos = 0;

                while (pos < headers.size()) {
                    auto end = headers.find('\n', pos);

                    if (end == std::string_view::npos)
                        end = headers.size();

                    auto line = headers.substr(pos, end - pos);

                    if (!line.empty() && line.back() == '\r')
                        line.remove_suffix(1);

                    if (!line.empty()) {
                        const auto colon = line.find(':');

                        if (colon == std::string_view::npos)
                            throw std::invalid_argument("Invalid multipart header: line = " + std::string(line));

                        auto name  = line.substr(0, colon);
                        auto value = line.substr(colon + 1);

                        while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                            value.remove_prefix(1);

                        while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
                            value.remove_suffix(1);

                        part.headers.set(name, value);
                        if (string_to_field(name) == field::content_disposition) {
                            auto [_, params, __] = parse_options_header(value);
                            filename             = params["filename"];
                        }
                    }

                    pos = end + (end < headers.size() ? 1 : 0);
                }

                buffer.erase(0, header_end + separator_size);
                state = State::body;
            }
        }

        // --------------------------------------------------------
        // Part body.
        // --------------------------------------------------------
        if (!filename.empty()) {
            auto root = std::filesystem::temp_directory_path() / boost::uuids::to_string(boost::uuids::random_generator()());
            std::filesystem::create_directories(root);
            root_dir = root.string();

            auto path        = root / filename;
            auto path_string = path.string();

            auto [file, ec] = std::pair<brb::file, boost::system::error_code>{};
            file.open(path_string.data(), boost::beast::file_mode::write, ec);
            if (ec)
                throw boost::system::system_error(ec);

            created_files.push_back(path_string);
            part.body = std::move(file);
        }

        if (state == State::body) {
            const auto pos = buffer.find(marker);

            if (pos == std::string::npos) {
                // Keep enough bytes to detect a split boundary, plus one
                // extra byte so a CR in front of the LF is never flushed.
                const auto keep = marker.size() + 1;

                if (buffer.size() > keep) {
                    const auto n = buffer.size() - keep;

                    std::visit(BodyAppend{buffer.data(), n}, part.body);
                    buffer.erase(0, n);
                }

                return;
            }

            const auto suffix_pos = pos + marker.size();

            // Wait until we can determine whether this is a valid boundary.
            if (suffix_pos >= buffer.size())
                return;

            const auto next = buffer[suffix_pos];

            if (next == '-') {
                if (buffer.size() < suffix_pos + 2)
                    return;

                if (buffer[suffix_pos + 1] != '-') {
                    // Not a valid boundary. Continue searching.
                    std::visit(BodyAppend{buffer.data(), pos + 1}, part.body);
                    buffer.erase(0, pos + 1);
                    continue;
                }
            } else if (next == '\n') {
            } else if (next == '\r') {
                if (buffer.size() < suffix_pos + 2)
                    return;

                if (buffer[suffix_pos + 1] != '\n') {
                    std::visit(BodyAppend{buffer.data(), pos + 1}, part.body);
                    buffer.erase(0, pos + 1);
                    continue;
                }
            } else {
                // Boundary-like text inside the actual body.
                std::visit(BodyAppend{buffer.data(), pos + 1}, part.body);
                buffer.erase(0, pos + 1);
                continue;
            }

            // Exclude the framing newline from the part body.
            auto body_size = pos;
            if (body_size > 0 && buffer[body_size - 1] == '\r')
                --body_size;

            std::visit(BodyAppend{buffer.data(), body_size, true}, part.body);

            buffer.erase(0, suffix_pos);
            state = State::ready; // must call consume() after this
            return;
        }

        // --------------------------------------------------------
        // Done.
        // --------------------------------------------------------
        if (state == State::done)
            return;

        throw std::invalid_argument("Invalid multipart parser state");
    }
}

// must be called when state == ready
auto brb::multipart::Feeder::consume() -> Part {
    auto ret = std::exchange(part, {});
    state    = State::suffix;
    feed("");
    return ret;
}

void brb::multipart::Feeder::remove_created_files() {
    for (auto &file : created_files) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }

    if (!root_dir.empty()) {
        std::error_code ec;
        std::filesystem::remove(root_dir, ec);
    }
}

std::string brb::multipart::Part::body_string() {
    return std::visit(BodyToString{}, body);
}

brb::file brb::multipart::Part::body_file(const std::string &file_path) {
    return std::visit(BodyToFile{file_path}, body);
}

size_t brb::multipart::Part::size(std::string_view boundary) const {
    size_t ret = 2 + boundary.size() + 2; // -- + boundary + crlf

    for (auto const &field : headers)
        ret += field.name_string().size() + 2 + field.value().size() + 2; // name + colon + value + crlf

    ret += 2 + std::visit(BodyLen{}, body) + 2; // crlf + body + crlf

    return ret;
}

std::string brb::multipart::Part::dump(std::string_view boundary) const {
    std::string out;
    out.reserve(size(boundary));

    // Boundary line
    out += "--";
    out += boundary;
    out += "\r\n";

    // Part headers
    for (auto const &field : headers) {
        out += field.name_string();
        out += ": ";
        out += field.value();
        out += "\r\n";
    }

    // Header/body separator
    out += "\r\n";

    std::visit(BodyRead{out}, body);

    // Separator before the next part
    out += "\r\n";

    return out;
}

brb::multipart::value::operator Part() const {
    std::string content_disposition = std::string(type);
    if (!name.empty()) {
        content_disposition += "; name=\"";
        content_disposition += name;
        content_disposition += '"';
    }

    Part part;
    part.headers.set(field::content_disposition, content_disposition);
    part.headers.set(field::content_type, content_type);
    part.body = value;

    return part;
}

brb::multipart::file::operator Part() const {
    std::string fname = filename.empty() ? path.filename().string() : std::string(filename);
    std::string content_disposition(type);

    if (!name.empty()) {
        content_disposition += "; name=\"";
        content_disposition += name;
        content_disposition += '"';
    }

    if (!fname.empty()) {
        content_disposition += "; filename=\"";
        content_disposition += fname;
        content_disposition += '"';
    }

    std::string path_str = path.string();
    std::string ext_str  = path.extension().string();

    auto [file, ec] = std::pair<brb::file, boost::system::error_code>{};
    file.open(path_str.c_str(), file_mode::scan, ec);
    if (ec)
        throw boost::system::system_error(ec);

    Part part;
    part.headers.set(field::content_disposition, content_disposition);
    part.headers.set(field::content_type, content_type.empty() ? brb::mime_type(ext_str) : content_type);
    part.body = std::move(file);

    return part;
}

brb::multipart::form_value::operator Part() const {
    return brb::multipart::value{"form-data", name, value, content_type};
}

brb::multipart::form_file::operator Part() const {
    return brb::multipart::file{"form-data", path, name, filename, content_type};
}
