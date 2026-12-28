#pragma once

#include "alethia/services/ports.hpp"

namespace alethia::adapters {

class FileSnapshotManager final : public services::ISnapshotManager {
public:
    [[nodiscard]] std::optional<std::string> resolve_current(
        const std::filesystem::path& alethia_dir) const override;

    [[nodiscard]] std::filesystem::path snapshot_dir(
        const std::filesystem::path& alethia_dir,
        const std::string& snapshot_id) const override;

    [[nodiscard]] std::string publish_snapshot(
        const std::filesystem::path& alethia_dir,
        const std::string& snapshot_id,
        const std::filesystem::path& staging_dir) const override;
};

} // namespace alethia::adapters
