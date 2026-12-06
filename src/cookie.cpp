module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <charconv>

module brb;

std::string brb::Cookie::dump() const {
    std::string result;
    result.reserve(name.size() + value.size() + 128);

    result += name;
    result += '=';
    result += value;

    const auto append = [&](std::string_view key, std::string_view value) {
        result += "; ";
        result += key;
        result += '=';
        result += value;
    };

    if (!path.empty())
        append("Path", path);

    if (!domain.empty())
        append("Domain", domain);

    if (!expires.empty())
        append("Expires", expires);

    if (max_age >= 0) {
        result += "; Max-Age=";
        result += std::to_string(max_age);
    }

    if (secure)
        result += "; Secure";

    if (http_only)
        result += "; HttpOnly";

    if (partitioned)
        result += "; Partitioned";

    for (auto &[k, v] : others) {
        result += "; ";
        result += k;
        if (!v.empty()) {
            result += "=";
            result += v;
        }
    }

    return result;
}

brb::Cookie brb::Cookie::parse(std::string_view s) {
    Cookie cookie;

    bool first = true;

    const auto [_, params, __] = parse_options_header(s, true);

    for (auto &[key, value] : params) {
        if (first) {
            first        = false;
            cookie.name  = key;
            cookie.value = value;
        }

        if (iequals(key, "Path")) {
            cookie.path = value;
        } else if (iequals(key, "Domain")) {
            cookie.domain = value;
        } else if (iequals(key, "Expires")) {
            cookie.expires = value;
        } else if (iequals(key, "Max-Age")) {
            int age              = -1;
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), age);

            if (ec == std::errc{} && ptr == value.data() + value.size())
                cookie.max_age = age;
            else
                cookie.others[std::string(key)] = value;
        } else if (iequals(key, "Secure")) {
            cookie.secure = true;
        } else if (iequals(key, "HttpOnly")) {
            cookie.http_only = true;
        } else if (iequals(key, "Partitioned")) {
            cookie.partitioned = true;
        } else {
            cookie.others[std::string(key)] = value;
        }
    }

    return cookie;
}
