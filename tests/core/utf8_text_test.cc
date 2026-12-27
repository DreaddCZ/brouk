#include "core/utf8_text.h"

#include <string>

#include <gtest/gtest.h>

namespace brouk {
namespace {

TEST(Utf8TextTest, CutsBetweenCharacters) {
  EXPECT_EQ(Utf8Prefix("abc", 5), "abc");
  EXPECT_EQ(Utf8Prefix("abc", 3), "abc");
  EXPECT_EQ(Utf8Prefix("abc", 2), "ab");
  EXPECT_EQ(Utf8Prefix("abc", 0), "");
  const std::string two = "a\xC5\x99";  // ř
  EXPECT_EQ(Utf8Prefix(two + "b", 3), two);
  EXPECT_EQ(Utf8Prefix(two + "b", 2), "a");
  const std::string four = "\xF0\x9F\x90\x9E";  // A beetle.
  EXPECT_EQ(Utf8Prefix(four + "b", 4), four);
  for (std::size_t max = 0; max < 4; ++max) {
    EXPECT_EQ(Utf8Prefix(four + "b", max), "") << max;
  }
}

TEST(Utf8TextTest, InvalidTextIsStillCut) {
  EXPECT_EQ(Utf8Prefix(std::string(10, '\x80'), 6).size(), 6U);
}

}  // namespace
}  // namespace brouk
