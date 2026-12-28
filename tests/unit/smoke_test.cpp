#include "alethia/adapters/placeholder.hpp"
#include "alethia/core/version.hpp"
#include "alethia/services/placeholder.hpp"

#include <gtest/gtest.h>

TEST(SmokeTest, LibrariesLinkAndExposeVersions) {
    EXPECT_EQ(alethia::core::version(), "0.1.0");
    EXPECT_EQ(alethia::services::services_abi_version(), 1);
    EXPECT_EQ(alethia::adapters::adapters_abi_version(), 1);
}
