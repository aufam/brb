#include <gtest/gtest.h>

import brb;

TEST(accepts, empty_header_returns_false) {
    auto accept = brb::parse_accept_header("");
    EXPECT_EQ(accept.quality("text/html"), 0);
}

TEST(accepts, exact_match) {
    auto accept = brb::parse_accept_header("text/html");
    EXPECT_EQ(accept.quality("text/html"), 1);
    EXPECT_EQ(accept.quality("application/json"), 0);
}

TEST(accepts, case_insensitive) {
    auto accept = brb::parse_accept_header("TEXT/HTML");
    EXPECT_EQ(accept.quality("text/html"), 1);
}

TEST(accepts, type_wildcard_matches_subtype) {
    auto accept = brb::parse_accept_header("application/*");
    EXPECT_EQ(accept.quality("application/json"), 1);
    EXPECT_EQ(accept.quality("application/xml"), 1);
    EXPECT_EQ(accept.quality("text/html"), 0);
}

TEST(accepts, star_star_matches_everything) {
    auto accept = brb::parse_accept_header("*/*");
    EXPECT_EQ(accept.quality("application/json"), 1);
    EXPECT_EQ(accept.quality("text/html"), 1);
    EXPECT_EQ(accept.quality("id-ID"), 0);
}

TEST(accepts, q_zero_does_not_match) {
    auto accept = brb::parse_accept_header("text/html;q=0");
    EXPECT_EQ(accept.quality("text/html"), 0);
    EXPECT_EQ(accept.best(), "");
}

TEST(accepts, q_zero_with_spaces) {
    auto accept = brb::parse_accept_header("text/html ; q=0");
    EXPECT_EQ(accept.quality("text/html"), 0);
    EXPECT_EQ(accept.best(), "");
}

TEST(accepts, multiple_values_one_matches) {
    auto accept = brb::parse_accept_header("text/plain, text/html");
    EXPECT_EQ(accept.quality("text/plain"), 1);
    EXPECT_EQ(accept.quality("text/html"), 1);
    EXPECT_EQ(accept.best(), "text/plain");
    EXPECT_EQ((accept.best_match({"text/html", "text/plain"})), "text/html");
    EXPECT_EQ((accept.best_match({"text/plain", "text/html"})), "text/plain");
}

TEST(accepts, q_zero_with_other_values) {
    auto accept = brb::parse_accept_header("text/*;q=1, text/html;q=0.5");
    EXPECT_EQ((accept.best_match({"text/html", "text/plain"})), "text/plain");
}
