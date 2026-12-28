#include "alethia/core/version.hpp"

#include <gtest/gtest.h>

TEST(SmokeTest, CoreLibraryExposesVersion) {
    EXPECT_EQ(alethia::core::version(), "0.1.0");
}
