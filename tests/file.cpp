#include <gtest/gtest.h>
#include <boost/beast.hpp>

import brb;

TEST(file, read_size) {
    auto f    = brb::open_file("README.md", brb::file_mode::read);
    auto size = brb::file_size(f);
    auto s    = brb::file_read(f, 5ul);
    EXPECT_EQ(s, "# brb");
    EXPECT_EQ(size, brb::file_size(f));

    auto ff = std::move(f);
    EXPECT_EQ(size, brb::file_size(ff));
}

TEST(file, scan_size) {
    auto f    = brb::open_file("README.md", brb::file_mode::scan);
    auto size = brb::file_size(f);
    auto s    = brb::file_read(f, 5ul);
    EXPECT_EQ(s, "# brb");
    EXPECT_EQ(size, brb::file_size(f));

    std::vector<brb::file> ff;
    ff.push_back(std::move(f));
    EXPECT_EQ(size, brb::file_size(ff[0]));
}

TEST(file, write_size) {
    auto f = brb::open_file("temp.md", brb::file_mode::write);
    brb::file_write(f, "# temp");
    brb::file_seek(f, 0);

    auto sz = brb::file_size(f);
    auto s  = brb::file_read(f);

    EXPECT_EQ(s, "# temp");
    EXPECT_NE(sz, 0ul);
    EXPECT_EQ(sz, brb::file_size(f));

    auto ff = std::move(f);
    EXPECT_EQ(sz, brb::file_size(ff));
}
