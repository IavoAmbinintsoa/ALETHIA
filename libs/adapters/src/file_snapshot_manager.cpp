#include "alethia/adapters/file_snapshot_manager.hpp"

#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace alethia::adapters {
namespace {

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) {
        s.pop_back();
    }
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])) != 0) {
        ++start;
    }
    return s.substr(start);
}

void fsync_directory(const std::filesystem::path& dir_path) {
    const int dir_fd = ::open(dir_path.c_str(), O_RDONLY | O_DIRECTORY);
    if (dir_fd >= 0) {
        ::fsync(dir_fd);
        ::close(dir_fd);
    }
}

void write_file_atomically(const std::filesystem::path& target, const std::string& contents) {
    const std::filesystem::path tmp_path = target.string() + ".tmp";
    const int fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        throw std::runtime_error("Cannot open temp file '" + tmp_path.string() + "': " + std::strerror(errno));
    }

    const char* ptr = contents.data();
    std::size_t rem = contents.size();
    while (rem > 0) {
        const ssize_t n = ::write(fd, ptr, rem);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            throw std::runtime_error("Failed writing '" + tmp_path.string() + "': " + std::strerror(err));
        }
        ptr += static_cast<std::size_t>(n);
        rem -= static_cast<std::size_t>(n);
    }

    if (::fsync(fd) != 0) {
        const int err = errno;
        ::close(fd);
        throw std::runtime_error("fsync failed on '" + tmp_path.string() + "': " + std::strerror(err));
    }
    ::close(fd);

    std::filesystem::rename(tmp_path, target);
    fsync_directory(target.parent_path());
}

} // namespace

std::optional<std::string> FileSnapshotManager::resolve_current(
    const std::filesystem::path& alethia_dir) const {
    const std::filesystem::path current_file = alethia_dir / "CURRENT";
    std::error_code ec;
    if (!std::filesystem::exists(current_file, ec)) {
        return std::nullopt;
    }

    std::ifstream ifs(current_file);
    if (!ifs) {
        return std::nullopt;
    }
    std::string line;
    std::getline(ifs, line);
    const std::string snap_id = trim(std::move(line));
    if (snap_id.empty()) {
        return std::nullopt;
    }

    const std::filesystem::path snap_path = snapshot_dir(alethia_dir, snap_id);
    if (!std::filesystem::exists(snap_path / "index.bin", ec) ||
        !std::filesystem::exists(snap_path / "catalog.sqlite", ec)) {
        return std::nullopt;
    }

    return snap_id;
}

std::filesystem::path FileSnapshotManager::snapshot_dir(
    const std::filesystem::path& alethia_dir,
    const std::string& snapshot_id) const {
    return alethia_dir / "snapshots" / snapshot_id;
}

std::string FileSnapshotManager::publish_snapshot(
    const std::filesystem::path& alethia_dir,
    const std::string& snapshot_id,
    const std::filesystem::path& staging_dir) const {
    const std::filesystem::path snapshots_root = alethia_dir / "snapshots";
    std::filesystem::create_directories(snapshots_root);

    std::string final_id = snapshot_id;
    std::filesystem::path final_dir = snapshots_root / final_id;
    if (std::filesystem::exists(final_dir)) {
        final_id += "_1";
        final_dir = snapshots_root / final_id;
    }

    std::filesystem::rename(staging_dir, final_dir);
    fsync_directory(snapshots_root);

    write_file_atomically(alethia_dir / "CURRENT", final_id + "\n");

    // Clean up stale snapshots once CURRENT points atomically to final_id.
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(snapshots_root, ec)) {
        if (ec) {
            break;
        }
        if (entry.path().filename() != final_id) {
            std::filesystem::remove_all(entry.path(), ec);
        }
    }

    return final_id;
}

} // namespace alethia::adapters
