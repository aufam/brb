module;

#include <boost/beast.hpp>
#include <boost/asio.hpp>

module brb;

auto brb::Context::res() -> response_header & {
    return std::visit([](auto &r) -> response_header & { return r.base(); }, response);
}

auto brb::Context::response_empty() -> empty_response_t & {
    response_match(
        [](auto &) {},
        [this](string_response_t &r) { response = empty_response_t(std::move(r.base())); },
        [this](file_response_t &r) { response = empty_response_t(std::move(r.base())); },
        [](auto &) { throw std::runtime_error("cannot convert buffer body to empty body"); }
    );
    return std::get<empty_response_t>(response);
}

auto brb::Context::response_string(std::optional<std::string> body) -> string_response_t & {
    response_match(
        [this, &body](empty_response_t &r) {
            auto res = string_response_t(std::move(r));
            if (body.has_value())
                res.body() = std::move(*body);

            response = std::move(res);
        },
        [](string_response_t &) {},
        [this, &body](file_response_t &r) {
            auto res = string_response_t(std::move(r.base()));

            if (body.has_value()) {
                res.body() = std::move(*body);
            } else if (r.body().file().is_open()) {
                res.body().resize(r.body().size());

                auto ec = beast::error_code();
                r.body().file().read(res.body().data(), res.body().size(), ec);

                if (ec)
                    throw beast::system_error(ec);
            }

            response = std::move(res);
        },
        [](auto &) { throw std::runtime_error("cannot convert buffer body to string body"); }
    );

    return std::get<string_response_t>(response);
}

auto brb::Context::response_file(const std::string &filepath) -> file_response_t & {
    response_match(
        [this, &filepath](empty_response_t &r) {
            auto res = file_response_t(std::move(r));

            if (!filepath.empty()) {
                auto ec = beast::error_code();
                res.body().open(filepath.c_str(), file_mode::scan, ec);
                if (ec)
                    throw beast::system_error(ec);
            }

            response = std::move(res);
        },
        [&](string_response_t &r) {
            if (filepath.empty())
                throw std::runtime_error("cannot convert string body to file body without specifying filepath");

            auto res = file_response_t(std::move(r.base()));
            auto ec  = beast::error_code();

            res.body().open(filepath.c_str(), file_mode::write, ec);
            if (ec)
                throw beast::system_error(ec);

            res.body().file().write(r.body().data(), r.body().size(), ec);
            if (ec)
                throw beast::system_error(ec);

            res.body().seek(0, ec);
            response = std::move(res);
        },
        [&filepath](file_response_t &r) {
            if (!filepath.empty()) {
                auto ec = beast::error_code();
                r.body().open(filepath.c_str(), file_mode::scan, ec);

                if (ec)
                    throw beast::system_error(ec);
            }
        },
        [](buffer_response_t &) { throw std::runtime_error("cannot convert buffer body to file body"); }
    );

    return std::get<file_response_t>(response);
}
auto brb::Context::response_buffer() -> std::pair<buffer_response_t &, serializer_t &> {
    response_match(
        [this](empty_response_t &r) { response = buffer_response_t(std::move(r)); },
        [](string_response_t &) { throw std::runtime_error("cannot convert string body to buffer body"); },
        [](file_response_t &) { throw std::runtime_error("cannot convert file body to buffer body"); },
        [](buffer_response_t &) {}
    );

    auto &res = std::get<buffer_response_t>(response);

    if (!serializer)
        serializer = std::make_unique<serializer_t>(res);

    return {res, *serializer};
}
