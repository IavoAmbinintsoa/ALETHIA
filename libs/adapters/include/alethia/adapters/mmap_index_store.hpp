#pragma once

#include "alethia/services/ports.hpp"

namespace alethia::adapters {

/// Versioned binary index store read via POSIX mmap.
class MmapIndexStore final : public services::IIndexStore {
public:
    static constexpr std::uint32_t kFormatVersion = 1;

    void write_binary_index(
        const std::filesystem::path& index_path,
        const core::InvertedIndex& index,
        const core::SparseMatrixCSC& graph,
        const services::SnapshotStats& stats) const override;

    [[nodiscard]] services::LoadedIndex load_binary_index(
        const std::filesystem::path& index_path,
        const std::string& snapshot_id) const override;
};

} // namespace alethia::adapters
