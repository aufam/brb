module;

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/url.hpp>
#include <filesystem>
#include <fstream>
#include <xxhash.h>

module brb.static_files;
import brb.date;

namespace fs = std::filesystem;

struct DirectoryEntry {
    std::string name;
    bool        is_dir = false;
};

struct MatchResult {
    std::string                 path     = {};
    bool                        redirect = false;
    std::vector<DirectoryEntry> entries  = {};
    bool                        is_dir   = false;
};

struct UploadResult {
    std::string path = {};
};

static std::optional<fs::path>
resolve_path(std::string_view root_uri, const std::string &uri, const brb::middlewares::static_files &opts) {
    if (!uri.starts_with(root_uri))
        return std::nullopt;

    if (uri.size() > root_uri.size() && !root_uri.ends_with('/') && uri[root_uri.size()] != '/')
        return std::nullopt;

    std::error_code ec;

    const auto root = fs::weakly_canonical(opts.dir, ec);
    if (ec)
        return std::nullopt;

    auto suffix = fs::path(uri.substr(root_uri.size())).relative_path();
    auto path   = fs::weakly_canonical(root / suffix, ec);
    if (ec)
        return std::nullopt;

    const auto rel = path.lexically_relative(root);
    if (rel.empty() && path != root)
        return std::nullopt;

    for (const auto &part : rel) {
        if (part == "..")
            return std::nullopt;
    }

    return path;
}

static UploadResult match_upload(std::string_view root_uri, const std::string &uri, const brb::middlewares::static_files &opts) {
    auto path = resolve_path(root_uri, uri, opts);
    if (!path)
        return {};

    std::error_code ec;

    if (!fs::is_directory(path->parent_path(), ec) || ec)
        return {};

    return {.path = path->string()};
}

static MatchResult match_file(std::string_view root_uri, const std::string &uri, const brb::middlewares::static_files &opts) {
    auto resolved = resolve_path(root_uri, uri, opts);
    if (!resolved)
        return {};

    auto path = *resolved;

    std::error_code ec;
    const bool      is_dir = fs::is_directory(path, ec);

    if (ec)
        return {};

    if (is_dir && !uri.ends_with('/'))
        return {.path = uri + '/', .redirect = true};

    // Try the requested file, then the SPA fallback.
    auto temp = path;

    for (int i = 0; i < 2; ++i) {
        const bool exists = fs::is_regular_file(path, ec);

        if (!ec && exists)
            return {.path = path.string()};

        if (!opts.spa)
            break;

        if (is_dir)
            path /= "index.html";
        else
            path += ".html";
    }

    path = temp;

    if (!is_dir || !opts.directory_listing)
        return {};

    std::vector<DirectoryEntry> entries;

    for (const auto &entry : fs::directory_iterator(path, ec)) {
        if (ec)
            return {};

        const auto name = entry.path().filename().string();

        if (!opts.dotfiles && name.starts_with('.'))
            continue;

        const bool entry_is_dir = entry.is_directory(ec);
        if (ec)
            return {};

        entries.push_back({
            .name   = name,
            .is_dir = entry_is_dir,
        });
    }

    if (ec)
        return {};

    std::ranges::sort(entries, {}, &DirectoryEntry::name);

    return {
        .path    = path.string(),
        .entries = std::move(entries),
        .is_dir  = true,
    };
}

/// Convert a filesystem timestamp to system_clock.
static std::chrono::system_clock::time_point to_system_clock(fs::file_time_type tp) {
    return std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        tp - fs::file_time_type::clock::now() + std::chrono::system_clock::now()
    );
}

static std::string etag_file(std::string const &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return {};

    XXH3_state_t *state = XXH3_createState();
    if (!state)
        return {};

    XXH3_128bits_reset(state);

    std::array<char, 8192> buf;
    while (f.read(buf.data(), buf.size()) || f.gcount())
        XXH3_128bits_update(state, buf.data(), f.gcount());

    auto hash = XXH3_128bits_digest(state);
    XXH3_freeState(state);

    char etag[33];
    std::snprintf(etag, sizeof(etag), "%016llx%016llx", (unsigned long long)hash.high64, (unsigned long long)hash.low64);

    return std::string("\"") + etag + "\"";
}

static std::string html_escape(std::string_view value) {
    std::string result;
    result.reserve(value.size());

    for (const char ch : value) {
        switch (ch) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '"': result += "&quot;"; break;
        case '\'': result += "&#39;"; break;
        default: result += ch; break;
        }
    }

    return result;
}

static std::string index(std::string_view uri, const std::vector<DirectoryEntry> &entries, bool upload) {
    auto replace = [](std::string &str, std::string_view from, std::string_view to) {
        for (size_t pos = 0; (pos = str.find(from, pos)) != std::string::npos; pos += to.size())
            str.replace(pos, from.size(), to);
    };

    std::string listing;

    for (const auto &entry : entries) {
        auto href = boost::urls::encode(entry.name, boost::urls::pchars);

        listing += R"html(
            <li class="$1">
                <a href="$2$3">$4$5</a>
            </li>
        )html";

        replace(listing, "$1", entry.is_dir ? "directory" : "file");
        replace(listing, "$2", href);
        replace(listing, "$3", entry.is_dir ? "/" : "");
        replace(listing, "$4", html_escape(entry.name));
        replace(listing, "$5", entry.is_dir ? "/" : "");
    }

    std::string upload_section;

    if (upload) {
        upload_section = R"html(
            <div class="upload">
                <div class="upload-row">
                    <input type="file" id="file">
                    <button id="upload" onclick="uploadFile()">Upload</button>
                </div>
                <div id="status"></div>
            </div>
            <script>
                async function uploadFile() {
                    const file = document.getElementById('file').files[0];
                    const button = document.getElementById('upload');
                    const status = document.getElementById('status');

                    if (!file) {
                        status.textContent = 'Choose a file first.';
                        return;
                    }

                    button.disabled = true;
                    status.textContent = 'Uploading ' + file.name + '...';

                    try {
                        const response = await fetch(
                            encodeURIComponent(file.name),
                            {
                                method: 'POST',
                                body: file
                            }
                        );

                        if (!response.ok)
                            throw new Error(response.status + ' ' + response.statusText);

                        status.textContent = 'Upload complete.';
                        location.reload();
                    } catch (error) {
                        status.textContent = 'Upload failed: ' + error.message;
                    } finally {
                        button.disabled = false;
                    }
                }
            </script>
        )html";
    }

    std::string body = R"html(
<!doctype html>
<html>
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Index of $1</title>

    <style>
        * { box-sizing: border-box; }

        body {
            margin: 0;
            padding: 40px 24px;
            background: #0f172a;
            color: #e2e8f0;
            font: 15px/1.6 system-ui, sans-serif;
        }

        main {
            max-width: 800px;
            margin: auto;
        }

        h1 {
            font-size: 28px;
            font-weight: 650;
            margin-bottom: 8px;
            overflow-wrap: anywhere;
        }

        .subtitle {
            color: #94a3b8;
            margin-bottom: 28px;
        }

        section {
            background: #1e293b;
            border: 1px solid #334155;
            border-radius: 12px;
            overflow: hidden;
        }

        ul {
            list-style: none;
            margin: 0;
            padding: 0;
        }

        li + li {
            border-top: 1px solid #334155;
        }

        li a {
            display: flex;
            align-items: center;
            gap: 12px;
            padding: 14px 18px;
            color: #cbd5e1;
            text-decoration: none;
            overflow-wrap: anywhere;
        }

        li a::before {
            flex-shrink: 0;
        }

        li.directory a::before {
            content: "📁";
        }

        li.file a::before {
            content: "📄";
        }

        li a:hover {
            background: #29364b;
            color: #60a5fa;
        }

        .upload {
            margin-bottom: 24px;
            padding: 20px;
            background: #1e293b;
            border: 1px solid #334155;
            border-radius: 12px;
        }

        .upload-row {
            display: flex;
            align-items: center;
            gap: 12px;
            flex-wrap: wrap;
        }

        input[type=file] {
            flex: 1;
            min-width: 200px;
            color: #94a3b8;
        }

        button {
            border: 0;
            border-radius: 8px;
            padding: 10px 18px;
            background: #3b82f6;
            color: white;
            font-weight: 600;
            cursor: pointer;
        }

        button:hover {
            background: #2563eb;
        }

        button:disabled {
            opacity: .5;
            cursor: wait;
        }

        #status {
            margin-top: 12px;
            color: #94a3b8;
        }
    </style>
</head>

<body>
    <main>
        <h1>Index of $1</h1>
        <div class="subtitle">Directory listing</div>

        $2

        <section>
            <ul>
                $3
            </ul>
        </section>
    </main>
</body>
</html>
)html";

    replace(body, "$1", html_escape(uri));
    replace(body, "$2", upload_section);
    replace(body, "$3", listing);

    return body;
}

auto brb::middlewares::static_files::operator()(Context &c) const -> awaitable<void> {
    auto &opts = *this;

    if (opts.upload && c.req().method() == verb::post) {
        auto result = match_upload(c.matched_path, c.url_path, opts);

        if (result.path.empty()) {
            co_await c.next();
            co_return;
        }

        std::error_code ec;

        if (fs::exists(result.path, ec)) {
            c.res().result(status::forbidden);
            c.res().reason("already exists");
            co_await c.write_response();
            co_return;
        }

        if (ec) {
            c.res().result(status::forbidden);
            c.res().reason(ec.message());
            co_await c.write_response();
            co_return;
        }

        // Write the raw request body to the destination file.
        request_parser<file_body> *parser = nullptr;

        try {
            parser = &c.parser_file(result.path);
        } catch (beast::system_error &e) {
            c.res().result(status::forbidden);
            c.res().reason(e.code().message());
        }

        if (parser != nullptr)
            co_await async_read(*c.stream, c.buffer, *parser);

        co_await c.write_response();
        co_return;
    }

    if (c.req().method() != verb::get) {
        co_await c.next();
        co_return;
    }

    auto result = match_file(c.matched_path, c.url_path, opts);

    if (result.path.empty() && !result.is_dir) {
        co_await c.next();
        co_return;
    }

    if (!opts.cache_control.empty())
        c.res().set(field::cache_control, opts.cache_control);

    if (result.is_dir) {
        co_await c.HTML(index(c.url_path, result.entries, opts.upload));
        co_return;
    }

    if (result.redirect) {
        auto uri   = boost::urls::url{};
        auto query = c.url.encoded_query();

        uri.set_path(result.path);

        if (!query.empty())
            uri.set_encoded_query(query);

        co_await c.redirect(uri.buffer(), status::moved_permanently);
        co_return;
    }

    std::string etag;

    if (opts.etag) {
        etag = etag_file(result.path);

        if (!etag.empty() && c.req()[field::if_none_match] == etag) {
            auto &res = c.response_empty();

            res.set(field::etag, etag);
            res.result(status::not_modified);

            co_await c.write_response();
            co_return;
        }
    }

    std::optional<std::string> last_modified;

    if (opts.last_modified) {
        std::error_code ec;
        const auto      file_time = fs::last_write_time(result.path, ec);

        if (!ec) {
            const auto modified = std::chrono::time_point_cast<std::chrono::seconds>(to_system_clock(file_time));

            last_modified = date::format(modified);

            if (auto val = c.req()[field::if_modified_since]; val != "") {
                auto since = date::parse(val);

                if (modified <= std::chrono::time_point_cast<std::chrono::seconds>(since)) {
                    auto &res = c.response_empty();

                    if (!etag.empty())
                        res.set(field::etag, etag);

                    res.set(field::last_modified, *last_modified);
                    res.result(status::not_modified);

                    co_await c.write_response();
                    co_return;
                }
            }
        }
    }

    auto &res = c.response_file(result.path);

    if (!etag.empty())
        res.set(field::etag, etag);

    if (last_modified)
        res.set(field::last_modified, *last_modified);

    res.set(field::content_type, mime_type(fs::path(result.path).extension().string()));

    res.result(status::ok);
    co_await c.write_response();
}
