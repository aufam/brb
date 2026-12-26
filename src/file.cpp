module;

#include <boost/beast.hpp>
#include <boost/uuid.hpp>
#include <filesystem>

module brb;

namespace {
    struct MimeMapping {
        std::string_view extension;
        std::string_view mime_type;
    };

    // The first extension for a MIME type is its preferred extension.
    constexpr MimeMapping mappings[] = {
        // Application
        {"7z",     "application/x-7z-compressed"                                              },
        {"abw",    "application/x-abiword"                                                    },
        {"arc",    "application/x-freearc"                                                    },
        {"azw",    "application/vnd.amazon.ebook"                                             },
        {"bin",    "application/octet-stream"                                                 },
        {"bz",     "application/x-bzip"                                                       },
        {"bz2",    "application/x-bzip2"                                                      },
        {"cda",    "application/x-cdf"                                                        },
        {"doc",    "application/msword"                                                       },
        {"docx",   "application/vnd.openxmlformats-officedocument.wordprocessingml.document"  },
        {"epub",   "application/epub+zip"                                                     },
        {"gz",     "application/gzip"                                                         },
        {"json",   "application/json"                                                         },
        {"jsonld", "application/ld+json"                                                      },
        {"pdf",    "application/pdf"                                                          },
        {"ppt",    "application/vnd.ms-powerpoint"                                            },
        {"pptx",   "application/vnd.openxmlformats-officedocument.presentationml.presentation"},
        {"rar",    "application/vnd.rar"                                                      },
        {"rtf",    "application/rtf"                                                          },
        {"sh",     "application/x-sh"                                                         },
        {"tar",    "application/x-tar"                                                        },
        {"wasm",   "application/wasm"                                                         },
        {"xls",    "application/vnd.ms-excel"                                                 },
        {"xlsx",   "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"        },
        {"xml",    "application/xml"                                                          },
        {"yaml",   "application/yaml"                                                         },
        {"yml",    "application/yaml"                                                         },
        {"zip",    "application/zip"                                                          },

        // Audio
        {"aac",    "audio/aac"                                                                },
        {"flac",   "audio/flac"                                                               },
        {"m4a",    "audio/mp4"                                                                },
        {"mid",    "audio/midi"                                                               },
        {"midi",   "audio/midi"                                                               },
        {"mp3",    "audio/mpeg"                                                               },
        {"ogg",    "audio/ogg"                                                                },
        {"oga",    "audio/ogg"                                                                },
        {"opus",   "audio/ogg"                                                                },
        {"wav",    "audio/wav"                                                                },
        {"weba",   "audio/webm"                                                               },

        // Font
        {"eot",    "application/vnd.ms-fontobject"                                            },
        {"otf",    "font/otf"                                                                 },
        {"ttf",    "font/ttf"                                                                 },
        {"woff",   "font/woff"                                                                },
        {"woff2",  "font/woff2"                                                               },

        // Image
        {"apng",   "image/apng"                                                               },
        {"avif",   "image/avif"                                                               },
        {"bmp",    "image/bmp"                                                                },
        {"gif",    "image/gif"                                                                },
        {"heic",   "image/heic"                                                               },
        {"heif",   "image/heif"                                                               },
        {"ico",    "image/vnd.microsoft.icon"                                                 },
        {"jpg",    "image/jpeg"                                                               },
        {"jpeg",   "image/jpeg"                                                               },
        {"jpe",    "image/jpeg"                                                               },
        {"png",    "image/png"                                                                },
        {"svg",    "image/svg+xml"                                                            },
        {"tif",    "image/tiff"                                                               },
        {"tiff",   "image/tiff"                                                               },
        {"webp",   "image/webp"                                                               },

        // Model / 3D
        {"3mf",    "model/3mf"                                                                },
        {"gltf",   "model/gltf+json"                                                          },
        {"glb",    "model/gltf-binary"                                                        },
        {"obj",    "model/obj"                                                                },
        {"stl",    "model/stl"                                                                },

        // Text
        {"css",    "text/css"                                                                 },
        {"csv",    "text/csv"                                                                 },
        {"html",   "text/html"                                                                },
        {"htm",    "text/html"                                                                },
        {"ics",    "text/calendar"                                                            },
        {"js",     "text/javascript"                                                          },
        {"mjs",    "text/javascript"                                                          },
        {"md",     "text/markdown"                                                            },
        {"txt",    "text/plain"                                                               },

        // Video
        {"3gp",    "video/3gpp"                                                               },
        {"3g2",    "video/3gpp2"                                                              },
        {"avi",    "video/x-msvideo"                                                          },
        {"m4v",    "video/x-m4v"                                                              },
        {"mkv",    "video/x-matroska"                                                         },
        {"mov",    "video/quicktime"                                                          },
        {"mp4",    "video/mp4"                                                                },
        {"mpeg",   "video/mpeg"                                                               },
        {"mpg",    "video/mpeg"                                                               },
        {"ogv",    "video/ogg"                                                                },
        {"ts",     "video/mp2t"                                                               },
        {"webm",   "video/webm"                                                               },
    };
} // namespace

std::string_view brb::mime_type(std::string_view extension) {
    extension = trim(extension);

    if (!extension.empty() && extension.front() == '.')
        extension.remove_prefix(1);

    for (auto const &mapping : mappings) {
        if (iequals(extension, mapping.extension))
            return mapping.mime_type;
    }

    return "application/octet-stream";
}

std::string_view brb::file_extension(std::string_view mime_type) {
    mime_type = trim(mime_type);

    // Ignore MIME parameters, e.g. "; charset=utf-8".
    if (auto pos = mime_type.find(';'); pos != std::string_view::npos)
        mime_type = trim(mime_type.substr(0, pos));

    for (auto const &mapping : mappings) {
        if (iequals(mime_type, mapping.mime_type)) {
            // Return the preferred extension, including the dot.
            return mapping.extension;
        }
    }

    return "bin";
}

auto brb::open_file(const std::string &path, boost::beast::file_mode mode) -> file {
    auto [file, ec] = std::pair<brb::file, boost::system::error_code>{};
    file.open(path.c_str(), mode, ec);
    if (ec)
        throw boost::system::system_error(ec);
    return std::move(file);
}

auto brb::temp_file(const std::string &subdir) -> std::pair<file, std::string> {
    auto dir = std::filesystem::temp_directory_path() / subdir;
    std::filesystem::create_directories(dir);
    auto path = dir / boost::uuids::to_string(boost::uuids::random_generator{}());
    auto file = open_file(path.string(), boost::beast::file_mode::write_new);
    return {std::move(file), path.string()};
}

void brb::close_file(brb::file &file) {
    boost::system::error_code ec;
    file.close(ec);
    if (ec)
        throw boost::system::system_error(ec);
}

void brb::copy_file(brb::file &from, brb::file &to) {
    file_seek(from, 0);
    file_seek(to, 0);

    std::array<char, 8192> buffer;
    for (auto sv = file_read_to(from, {.data = buffer.data(), .size = buffer.size()}); !sv.empty();
         sv      = file_read_to(from, {.data = buffer.data(), .size = buffer.size()})) {
        file_write(to, sv);
    }
}

void brb::copy_file(brb::file &from, const std::string &dest, bool overwrite_existing) {
    auto to = open_file(dest, overwrite_existing ? brb::file_mode::write : brb::file_mode::write_new);
    copy_file(from, to);
}

void brb::file_write(brb::file &file, std::string_view data) {
    boost::beast::error_code ec;
    file.write(data.data(), data.size(), ec);
    if (ec)
        throw boost::beast::system_error(ec);
}

auto brb::file_read(const brb::file &file, size_t max) -> std::string {
    std::string temp;
    if (max == std::string::npos)
        max = file_size(file) - file_pos(file);

    temp.resize(max);

    auto sv = file_read_to(file, {temp.data(), temp.size()});

    temp.resize(sv.size());
    return temp;
}

auto brb::file_read_to(const brb::file &file, buffer_view buffer) -> std::string_view {
    if (buffer.data == nullptr || buffer.size == 0)
        return "";

    boost::beast::error_code ec;

    auto len = file.read(buffer.data, buffer.size, ec);
    if (ec)
        throw boost::beast::system_error(ec);

    return std::string_view{static_cast<const char *>(buffer.data), len};
}

void brb::file_seek(boost::beast::file &file, size_t offset) {
    boost::beast::error_code ec;
    file.seek(offset, ec);
    if (ec)
        throw boost::beast::system_error(ec);
}

size_t brb::file_size(const boost::beast::file &file) {
    boost::beast::error_code ec;

    auto ret = file.size(ec);
    if (ec)
        throw boost::beast::system_error(ec);

    return ret;
}

size_t brb::file_pos(const boost::beast::file &file) {
    boost::beast::error_code ec;

    auto ret = file.pos(ec);
    if (ec)
        throw boost::beast::system_error(ec);

    return ret;
}
