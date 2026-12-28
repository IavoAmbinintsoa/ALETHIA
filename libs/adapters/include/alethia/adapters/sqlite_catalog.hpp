#pragma once

#include "alethia/services/ports.hpp"

namespace alethia::adapters {

class SqliteCatalogRepository final : public services::ICatalogRepository {
public:
    void write_catalog(
        const std::filesystem::path& catalog_path,
        const std::string& snapshot_id,
        const std::vector<services::DocumentRecord>& documents,
        const std::vector<services::PageRecord>& pages) const override;

    [[nodiscard]] std::optional<services::DocumentRecord> get_document(
        const std::filesystem::path& catalog_path,
        core::DocumentId doc_id) const override;

    [[nodiscard]] std::vector<services::DocumentRecord> list_documents(
        const std::filesystem::path& catalog_path) const override;

    [[nodiscard]] std::vector<services::PageRecord> get_document_pages(
        const std::filesystem::path& catalog_path,
        core::DocumentId doc_id) const override;
};

} // namespace alethia::adapters
