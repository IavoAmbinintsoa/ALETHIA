#include "alethia/adapters/mmap_index_store.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace alethia::adapters {
namespace {

constexpr char kMagic[8] = {'A', 'L', 'E', 'T', 'H', 'I', 'A', '\0'};

struct IndexFileHeader {
    char magic[8];
    std::uint32_t format_version;
    std::uint32_t reserved;
    std::uint64_t num_docs;
    std::uint64_t num_pages;
    std::uint64_t vocab_size;
    std::uint64_t total_postings;
    std::uint64_t nnz_graph;
    std::uint64_t k_neighbors;
    double beta_citation;
    std::uint64_t doc_norms_offset;
    std::uint64_t doc_lengths_offset;
    std::uint64_t term_entries_offset;
    std::uint64_t string_pool_offset;
    std::uint64_t string_pool_size;
    std::uint64_t postings_offset;
    std::uint64_t graph_col_ptrs_offset;
    std::uint64_t graph_dangling_offset;
    std::uint64_t graph_rows_offset;
    std::uint64_t graph_vals_offset;
    std::uint64_t total_file_size;
};

struct BinaryTermEntry {
    std::uint64_t str_offset;
    std::uint32_t str_len;
    std::uint32_t reserved;
    std::uint64_t postings_index;
    std::uint64_t postings_count;
};

struct BinaryPosting {
    std::uint32_t doc_id;
    std::uint32_t tf;
};

static_assert(sizeof(BinaryTermEntry) == 32, "Unexpected BinaryTermEntry size");
static_assert(sizeof(BinaryPosting) == 8, "Unexpected BinaryPosting size");

std::uint64_t align8(std::uint64_t val) noexcept {
    return (val + 7ULL) & ~7ULL;
}

void write_all(int fd, const void* data, std::size_t size) {
    const auto* ptr = static_cast<const std::uint8_t*>(data);
    std::size_t remaining = size;
    while (remaining > 0) {
        const ssize_t written = ::write(fd, ptr, remaining);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(std::string("Failed writing index file: ") + std::strerror(errno));
        }
        ptr += static_cast<std::size_t>(written);
        remaining -= static_cast<std::size_t>(written);
    }
}

void pad_to_8(int fd, std::uint64_t& cursor) {
    const std::uint64_t target = align8(cursor);
    if (target > cursor) {
        const std::uint8_t zeros[8] = {};
        write_all(fd, zeros, static_cast<std::size_t>(target - cursor));
        cursor = target;
    }
}

class MmapGuard {
public:
    explicit MmapGuard(const std::filesystem::path& path) {
        fd_ = ::open(path.c_str(), O_RDONLY);
        if (fd_ < 0) {
            throw std::runtime_error("Cannot open index file '" + path.string() + "': " + std::strerror(errno));
        }

        struct stat st {};
        if (::fstat(fd_, &st) != 0) {
            const int err = errno;
            ::close(fd_);
            throw std::runtime_error("fstat failed on '" + path.string() + "': " + std::strerror(err));
        }
        if (st.st_size <= 0) {
            ::close(fd_);
            throw std::runtime_error("Index file is empty: " + path.string());
        }
        size_ = static_cast<std::size_t>(st.st_size);

        void* mapped = ::mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0);
        if (mapped == MAP_FAILED) {
            const int err = errno;
            ::close(fd_);
            throw std::runtime_error("mmap failed on '" + path.string() + "': " + std::strerror(err));
        }
        data_ = static_cast<const std::uint8_t*>(mapped);
    }

    ~MmapGuard() {
        if (data_ != nullptr) {
            ::munmap(const_cast<std::uint8_t*>(data_), size_);
        }
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    MmapGuard(const MmapGuard&) = delete;
    MmapGuard& operator=(const MmapGuard&) = delete;

    [[nodiscard]] const std::uint8_t* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }

private:
    int fd_ = -1;
    std::size_t size_ = 0;
    const std::uint8_t* data_ = nullptr;
};

void check_range(std::uint64_t offset, std::uint64_t bytes, std::uint64_t total_size, const char* label) {
    if (offset > total_size || bytes > total_size - offset) {
        throw std::runtime_error(std::string("Corrupt binary index: section out of bounds: ") + label);
    }
}

} // namespace

void MmapIndexStore::write_binary_index(
    const std::filesystem::path& index_path,
    const core::InvertedIndex& index,
    const core::SparseMatrixCSC& graph,
    const services::SnapshotStats& stats) const {
    if (index.num_docs() != graph.num_docs) {
        throw std::invalid_argument("index and graph document counts do not match");
    }

    std::filesystem::create_directories(index_path.parent_path());

    const auto& vocab = index.vocabulary();
    const auto& postings = index.postings();
    const auto& doc_norms = index.doc_norms();
    const auto& doc_lengths = index.doc_lengths();

    std::uint64_t total_postings = 0;
    std::uint64_t string_pool_size = 0;
    std::vector<BinaryTermEntry> term_entries;
    term_entries.reserve(vocab.size());

    for (std::size_t t = 0; t < vocab.size(); ++t) {
        term_entries.push_back(BinaryTermEntry{
            string_pool_size,
            static_cast<std::uint32_t>(vocab[t].size()),
            0U,
            total_postings,
            static_cast<std::uint64_t>(postings[t].size()),
        });
        string_pool_size += vocab[t].size();
        total_postings += postings[t].size();
    }

    std::vector<BinaryPosting> flat_postings;
    flat_postings.reserve(static_cast<std::size_t>(total_postings));
    for (const auto& plist : postings) {
        for (const auto& p : plist) {
            flat_postings.push_back(BinaryPosting{p.doc_id, p.tf});
        }
    }

    const std::size_t n = graph.num_docs;
    const std::uint64_t nnz = graph.nnz();
    std::vector<std::uint64_t> col_ptrs(n + 1, 0);
    std::vector<std::uint32_t> graph_rows;
    std::vector<double> graph_vals;
    graph_rows.reserve(static_cast<std::size_t>(nnz));
    graph_vals.reserve(static_cast<std::size_t>(nnz));

    for (std::size_t j = 0; j < n; ++j) {
        col_ptrs[j] = graph_rows.size();
        for (const auto& e : graph.columns[j]) {
            graph_rows.push_back(e.row);
            graph_vals.push_back(e.value);
        }
    }
    col_ptrs[n] = graph_rows.size();

    IndexFileHeader header{};
    std::memcpy(header.magic, kMagic, sizeof(kMagic));
    header.format_version = kFormatVersion;
    header.num_docs = n;
    header.num_pages = stats.num_pages;
    header.vocab_size = vocab.size();
    header.total_postings = total_postings;
    header.nnz_graph = nnz;
    header.k_neighbors = stats.k_neighbors;
    header.beta_citation = stats.beta_citation;
    header.string_pool_size = string_pool_size;

    std::uint64_t cursor = align8(sizeof(IndexFileHeader));
    header.doc_norms_offset = cursor;
    cursor = align8(cursor + n * sizeof(double));

    header.doc_lengths_offset = cursor;
    cursor = align8(cursor + n * sizeof(std::uint32_t));

    header.term_entries_offset = cursor;
    cursor = align8(cursor + term_entries.size() * sizeof(BinaryTermEntry));

    header.string_pool_offset = cursor;
    cursor = align8(cursor + string_pool_size);

    header.postings_offset = cursor;
    cursor = align8(cursor + flat_postings.size() * sizeof(BinaryPosting));

    header.graph_col_ptrs_offset = cursor;
    cursor = align8(cursor + (n + 1) * sizeof(std::uint64_t));

    header.graph_dangling_offset = cursor;
    cursor = align8(cursor + n * sizeof(std::uint8_t));

    header.graph_rows_offset = cursor;
    cursor = align8(cursor + nnz * sizeof(std::uint32_t));

    header.graph_vals_offset = cursor;
    cursor = align8(cursor + nnz * sizeof(double));

    header.total_file_size = cursor;

    const int fd = ::open(index_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        throw std::runtime_error("Cannot create index file '" + index_path.string() + "': " + std::strerror(errno));
    }

    try {
        std::uint64_t written_cursor = 0;
        write_all(fd, &header, sizeof(header));
        written_cursor += sizeof(header);
        pad_to_8(fd, written_cursor);

        if (!doc_norms.empty()) {
            write_all(fd, doc_norms.data(), doc_norms.size() * sizeof(double));
            written_cursor += doc_norms.size() * sizeof(double);
        }
        pad_to_8(fd, written_cursor);

        if (!doc_lengths.empty()) {
            write_all(fd, doc_lengths.data(), doc_lengths.size() * sizeof(std::uint32_t));
            written_cursor += doc_lengths.size() * sizeof(std::uint32_t);
        }
        pad_to_8(fd, written_cursor);

        if (!term_entries.empty()) {
            write_all(fd, term_entries.data(), term_entries.size() * sizeof(BinaryTermEntry));
            written_cursor += term_entries.size() * sizeof(BinaryTermEntry);
        }
        pad_to_8(fd, written_cursor);

        for (const auto& word : vocab) {
            if (!word.empty()) {
                write_all(fd, word.data(), word.size());
                written_cursor += word.size();
            }
        }
        pad_to_8(fd, written_cursor);

        if (!flat_postings.empty()) {
            write_all(fd, flat_postings.data(), flat_postings.size() * sizeof(BinaryPosting));
            written_cursor += flat_postings.size() * sizeof(BinaryPosting);
        }
        pad_to_8(fd, written_cursor);

        write_all(fd, col_ptrs.data(), col_ptrs.size() * sizeof(std::uint64_t));
        written_cursor += col_ptrs.size() * sizeof(std::uint64_t);
        pad_to_8(fd, written_cursor);

        if (!graph.dangling.empty()) {
            write_all(fd, graph.dangling.data(), graph.dangling.size() * sizeof(std::uint8_t));
            written_cursor += graph.dangling.size() * sizeof(std::uint8_t);
        }
        pad_to_8(fd, written_cursor);

        if (!graph_rows.empty()) {
            write_all(fd, graph_rows.data(), graph_rows.size() * sizeof(std::uint32_t));
            written_cursor += graph_rows.size() * sizeof(std::uint32_t);
        }
        pad_to_8(fd, written_cursor);

        if (!graph_vals.empty()) {
            write_all(fd, graph_vals.data(), graph_vals.size() * sizeof(double));
            written_cursor += graph_vals.size() * sizeof(double);
        }
        pad_to_8(fd, written_cursor);

        if (written_cursor != header.total_file_size) {
            throw std::runtime_error("Internal size mismatch while writing binary index");
        }
        if (::fsync(fd) != 0) {
            throw std::runtime_error(std::string("fsync failed on index file: ") + std::strerror(errno));
        }
        ::close(fd);
    } catch (...) {
        ::close(fd);
        throw;
    }
}

services::LoadedIndex MmapIndexStore::load_binary_index(
    const std::filesystem::path& index_path,
    const std::string& snapshot_id) const {
    const MmapGuard map(index_path);
    if (map.size() < sizeof(IndexFileHeader)) {
        throw std::runtime_error("Corrupt binary index: smaller than header");
    }

    IndexFileHeader header{};
    std::memcpy(&header, map.data(), sizeof(IndexFileHeader));

    if (std::memcmp(header.magic, kMagic, sizeof(kMagic)) != 0) {
        throw std::runtime_error("Invalid binary index magic header: " + index_path.string());
    }
    if (header.format_version != kFormatVersion) {
        throw std::runtime_error(
            "Unsupported binary index format version: " + std::to_string(header.format_version));
    }
    if (header.total_file_size != map.size()) {
        throw std::runtime_error("Corrupt binary index: file size mismatch");
    }

    const std::uint64_t total_sz = header.total_file_size;
    check_range(header.doc_norms_offset, header.num_docs * sizeof(double), total_sz, "doc_norms");
    check_range(header.doc_lengths_offset, header.num_docs * sizeof(std::uint32_t), total_sz, "doc_lengths");
    check_range(header.term_entries_offset, header.vocab_size * sizeof(BinaryTermEntry), total_sz, "term_entries");
    check_range(header.string_pool_offset, header.string_pool_size, total_sz, "string_pool");
    check_range(header.postings_offset, header.total_postings * sizeof(BinaryPosting), total_sz, "postings");
    check_range(header.graph_col_ptrs_offset, (header.num_docs + 1) * sizeof(std::uint64_t), total_sz, "col_ptrs");
    check_range(header.graph_dangling_offset, header.num_docs * sizeof(std::uint8_t), total_sz, "dangling");
    check_range(header.graph_rows_offset, header.nnz_graph * sizeof(std::uint32_t), total_sz, "graph_rows");
    check_range(header.graph_vals_offset, header.nnz_graph * sizeof(double), total_sz, "graph_vals");

    const auto n = static_cast<std::size_t>(header.num_docs);
    std::vector<double> doc_norms(n);
    std::vector<std::uint32_t> doc_lengths(n);
    if (n > 0) {
        std::memcpy(doc_norms.data(), map.data() + header.doc_norms_offset, n * sizeof(double));
        std::memcpy(doc_lengths.data(), map.data() + header.doc_lengths_offset, n * sizeof(std::uint32_t));
    }

    const auto* entries_ptr =
        reinterpret_cast<const BinaryTermEntry*>(map.data() + header.term_entries_offset);
    const char* str_pool = reinterpret_cast<const char*>(map.data() + header.string_pool_offset);
    const auto* postings_ptr =
        reinterpret_cast<const BinaryPosting*>(map.data() + header.postings_offset);

    std::vector<std::string> vocabulary;
    std::vector<std::vector<core::Posting>> postings;
    vocabulary.reserve(static_cast<std::size_t>(header.vocab_size));
    postings.reserve(static_cast<std::size_t>(header.vocab_size));

    for (std::size_t t = 0; t < static_cast<std::size_t>(header.vocab_size); ++t) {
        const BinaryTermEntry& te = entries_ptr[t];
        if (te.str_offset > header.string_pool_size ||
            te.str_len > header.string_pool_size - te.str_offset) {
            throw std::runtime_error("Corrupt binary index: term string out of bounds");
        }
        if (te.postings_index > header.total_postings ||
            te.postings_count > header.total_postings - te.postings_index) {
            throw std::runtime_error("Corrupt binary index: postings slice out of bounds");
        }

        vocabulary.emplace_back(str_pool + te.str_offset, te.str_len);
        std::vector<core::Posting> plist;
        plist.reserve(static_cast<std::size_t>(te.postings_count));
        for (std::size_t p = 0; p < static_cast<std::size_t>(te.postings_count); ++p) {
            const BinaryPosting& bp = postings_ptr[te.postings_index + p];
            plist.push_back(core::Posting{bp.doc_id, bp.tf});
        }
        postings.push_back(std::move(plist));
    }

    core::SparseMatrixCSC graph;
    graph.num_docs = n;
    graph.columns.resize(n);
    graph.dangling.resize(n);

    const auto* col_ptrs =
        reinterpret_cast<const std::uint64_t*>(map.data() + header.graph_col_ptrs_offset);
    if (n > 0) {
        std::memcpy(graph.dangling.data(), map.data() + header.graph_dangling_offset, n * sizeof(std::uint8_t));
    }
    const auto* rows_ptr = reinterpret_cast<const std::uint32_t*>(map.data() + header.graph_rows_offset);
    const auto* vals_ptr = reinterpret_cast<const double*>(map.data() + header.graph_vals_offset);

    for (std::size_t j = 0; j < n; ++j) {
        const std::uint64_t start = col_ptrs[j];
        const std::uint64_t end = col_ptrs[j + 1];
        if (end < start || end > header.nnz_graph) {
            throw std::runtime_error("Corrupt binary index: invalid CSC column pointers");
        }
        graph.columns[j].reserve(static_cast<std::size_t>(end - start));
        for (std::uint64_t idx = start; idx < end; ++idx) {
            graph.columns[j].push_back(core::SparseMatrixCSC::Entry{rows_ptr[idx], vals_ptr[idx]});
        }
    }

    core::InvertedIndex inv_index = core::InvertedIndex::from_raw(
        n,
        std::move(vocabulary),
        std::move(postings),
        std::move(doc_norms),
        std::move(doc_lengths));

    services::SnapshotStats stats{
        snapshot_id,
        header.format_version,
        static_cast<std::size_t>(header.num_docs),
        static_cast<std::size_t>(header.num_pages),
        static_cast<std::size_t>(header.vocab_size),
        static_cast<std::size_t>(header.nnz_graph),
        graph.dangling_count(),
        static_cast<std::size_t>(header.k_neighbors),
        header.beta_citation,
    };

    return services::LoadedIndex{
        std::move(inv_index),
        std::move(graph),
        std::move(stats),
    };
}

} // namespace alethia::adapters
