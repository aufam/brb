module;

#include <boost/beast.hpp>

module brb;

brb::OptionsHeader brb::parse_options_header(std::string_view sv, bool no_value) noexcept {
    OptionsHeader result;

    auto skip_ows = [&] {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t'))
            sv.remove_prefix(1);
    };

    auto is_token = [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '!' || c == '#' || c == '$' ||
               c == '%' || c == '&' || c == '\'' || c == '*' || c == '+' || c == '-' || c == '.' || c == '^' || c == '_' ||
               c == '`' || c == '|' || c == '~';
    };

    // Skip malformed input until the next delimiter.
    auto skip_to_delimiter = [&] {
        bool quoted  = false;
        bool escaped = false;

        while (!sv.empty()) {
            char c = sv.front();
            sv.remove_prefix(1);

            if (escaped) {
                escaped = false;
                continue;
            }

            if (quoted && c == '\\') {
                escaped = true;
                continue;
            }

            if (c == '"') {
                quoted = !quoted;
                continue;
            }

            if (!quoted && (c == ';' || c == ','))
                return c;
        }

        return '\0';
    };

    skip_ows();

    // Parse the primary value.
    if (!no_value) {
        auto start = sv.data();

        while (!sv.empty() && sv.front() != ';' && sv.front() != ',')
            sv.remove_prefix(1);

        auto end = sv.data();

        while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
            --end;

        result.value = {start, static_cast<size_t>(end - start)};
    }

    bool first_parameter = no_value;

    // Parse parameters.
    while (!sv.empty()) {
        skip_ows();

        if (sv.empty())
            break;

        if (sv.front() == ',') {
            sv.remove_prefix(1);
            skip_ows();
            result.next = sv;
            break;
        }

        if (sv.front() == ';') {
            sv.remove_prefix(1);
            skip_ows();
        } else if (first_parameter) {
            first_parameter = false;
        } else {
            break;
        }

        first_parameter = false;

        // Parameter name.
        auto name_start = sv.data();

        while (!sv.empty() && is_token(static_cast<unsigned char>(sv.front())))
            sv.remove_prefix(1);

        if (sv.empty() || sv.front() != '=') {
            auto delimiter = skip_to_delimiter();

            if (delimiter == ',') {
                skip_ows();
                result.next = sv;
                break;
            }

            continue;
        }

        std::string_view name{name_start, static_cast<size_t>(sv.data() - name_start)};

        // '=' must not have whitespace around it.
        sv.remove_prefix(1);

        if (sv.empty())
            break;

        std::string value;

        if (sv.front() == '"') {
            // Quoted parameter value.
            sv.remove_prefix(1);

            bool closed = false;

            while (!sv.empty()) {
                char c = sv.front();
                sv.remove_prefix(1);

                if (c == '"') {
                    closed = true;
                    break;
                }

                if (c == '\\' && !sv.empty()) {
                    c = sv.front();
                    sv.remove_prefix(1);
                }

                value.push_back(c);
            }

            if (!closed)
                break;
        } else {
            // Token parameter value.
            auto value_start = sv.data();

            while (!sv.empty() && is_token(static_cast<unsigned char>(sv.front())))
                sv.remove_prefix(1);

            value.assign(value_start, static_cast<size_t>(sv.data() - value_start));
        }

        result.params.insert_or_assign(name, std::move(value));

        skip_ows();

        if (sv.empty())
            break;

        if (sv.front() == ';')
            continue;

        if (sv.front() == ',') {
            sv.remove_prefix(1);
            skip_ows();
            result.next = sv;
            break;
        }

        auto delimiter = skip_to_delimiter();

        if (delimiter == ',') {
            skip_ows();
            result.next = sv;
            break;
        }
    }

    return result;
}

auto brb::parse_accept_header(std::string_view header) -> AcceptHeader {
    AcceptHeader ret;
    while (!header.empty()) {
        auto [value, params, next] = parse_options_header(header);
        header                     = next;

        auto  s = params["q"];
        float q = 0.0;

        if (s.empty()) {
            q = 1;
            ret.entries.push_back({value, q});
            continue;
        }

        if (s.front() != '0' && s.front() != '1')
            throw std::invalid_argument("Invalid quality value");

        if (s.size() == 1) {
            q = s.front() - '0';
            ret.entries.push_back({value, q});
            continue;
        }

        if (s[1] != '.' || s.size() > 5)
            throw std::invalid_argument("Invalid quality value");

        float divisor = 10.0;

        for (char c : s.substr(2)) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                throw std::invalid_argument("Invalid quality value");

            if (s.front() == '1' && c != '0')
                throw std::invalid_argument("Invalid quality value");

            q += (c - '0') / divisor;
            divisor *= 10.0;
        }

        ret.entries.push_back({value, q});
    }

    std::ranges::sort(ret.entries, std::ranges::greater{}, &AcceptHeader::Entry::quality);

    return ret;
}

auto brb::AcceptHeader::quality(std::string_view sv) const -> float {
    const auto npos     = std::string_view::npos;
    auto       sv_pos   = sv.find("/");
    float      fallback = 0;
    int        level    = 0; // confidence level

    for (auto [v, q] : entries) { // already sorted by quality
        if (v.empty())
            continue;

        if (iequals(sv, v))
            return q;

        auto pos = v.find("/");
        if (level < 1 && v == "*") {
            fallback = q;
            level    = 1;
        } else if (level < 2 && v == "*/*" && sv_pos != npos) {
            fallback = q;
            level    = 2;
        } else if (level < 3 && v.ends_with("/*") && pos == sv_pos && v.substr(0, pos) == sv.substr(0, pos)) {
            fallback = q;
            level    = 3;
        }
    }

    return fallback;
}

auto brb::AcceptHeader::best_match(std::vector<std::string_view> matches, std::string_view fallback) const -> std::string_view {
    float best_q = 0;
    auto  best   = fallback;

    for (auto sv : matches) {
        auto q = quality(sv);

        if (q > best_q) {
            best_q = q;
            best   = sv;
        }
    }

    return best;
}

std::string_view brb::trim(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }

    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }

    return value;
}

bool brb::iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;

    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }

    return true;
}

static void header_append(brb::response_header &res, brb::field field, std::string_view value) {
    auto val = res[field];
    if (val.empty()) {
        res.set(field, value);
    } else {
        res.set(field, std::string(val) + ", " + std::string(value));
    }
}

std::vector<std::string_view> brb::Context::content_encoding() const {
    std::vector<std::string_view> ret;
    for (std::string_view h = req()[field::content_encoding]; !h.empty();) {
        auto [value, params, next] = parse_options_header(h);
        ret.push_back(value);
        h = next;
    }

    return ret;
}

bool brb::Context::is_encoded(std::string_view encoding) const {
    for (std::string_view h = req()[field::content_encoding]; !h.empty();) {
        auto [value, params, next] = parse_options_header(h);
        if (iequals(value, encoding))
            return true;
        h = next;
    }

    return false;
}

auto brb::Context::content_encoding(std::string_view value) -> Context & {
    header_append(res(), field::content_encoding, value);
    return *this;
}

auto brb::Context::vary(std::string_view value) -> Context & {
    header_append(res(), field::vary, value);
    return *this;
}
