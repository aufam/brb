module;

#include <boost/beast.hpp>
#include <boost/asio.hpp>

module brb;

auto brb::Context::req() const -> const request_header & {
    return parser_visit([](const auto &p) -> const request_header & { return p.get().base(); });
}

auto brb::Context::parser_empty() -> empty_parser_t & {
    using R = empty_parser_t;
    return parser_match(
        [](empty_parser_t &p) -> R & { return p; },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to string parser"); },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to file parser"); },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to buffer parser"); }
    );
}

auto brb::Context::parser_string() -> string_parser_t & {
    using R = string_parser_t;
    return parser_match(
        [this](empty_parser_t &p) -> R & {
            auto uptr = std::make_unique<R>(std::move(p));
            auto ptr  = uptr.get();
            parser    = std::move(uptr);
            return *ptr;
        },
        [](string_parser_t &p) -> R & { return p; },
        [this](file_parser_t &p) -> R & {
            if (!p.is_done())
                throw std::runtime_error("the parser is already converted to file parser and it's not done");

            auto &file = p.get().body().file();

            file_seek(file, 0);
            auto body = file_read(file);

            auto uptr         = std::make_unique<string_parser_t>(std::move(p.get().base()));
            auto ptr          = uptr.get();
            ptr->get().body() = std::move(body);
            parser            = std::move(uptr);
            return *ptr;
        },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to buffer parser"); }
    );
}

auto brb::Context::parser_file(const std::string &filepath) -> file_parser_t & {
    using R = file_parser_t;
    return parser_match(
        [&](empty_parser_t &p) -> R & {
            auto uptr = std::make_unique<R>(std::move(p));
            auto ptr  = uptr.get();

            if (!filepath.empty()) {
                auto ec = beast::error_code();
                ptr->get().body().open(filepath.c_str(), file_mode::write, ec);
                if (ec)
                    throw beast::system_error(ec);
            }

            parser = std::move(uptr);
            return *ptr;
        },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to string parser"); },
        [](file_parser_t &p) -> R & { return p; },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to buffer parser"); }
    );
}

auto brb::Context::parser_buffer() -> buffer_parser_t & {
    using R = buffer_parser_t;
    return parser_match(
        [this](empty_parser_t &p) -> R & {
            auto uptr = std::make_unique<R>(std::move(p));
            auto ptr  = uptr.get();
            parser    = std::move(uptr);
            return *ptr;
        },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to string parser"); },
        [](auto &) -> R & { throw std::runtime_error("the parser is already converted to file parser"); },
        [](buffer_parser_t &p) -> R & { return p; }
    );
}
