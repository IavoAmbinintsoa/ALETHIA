#pragma once

#include <string_view>

namespace alethia::core {

/// Returns the semantic version of Alethia core library.
std::string_view version() noexcept;

} // namespace alethia::core
