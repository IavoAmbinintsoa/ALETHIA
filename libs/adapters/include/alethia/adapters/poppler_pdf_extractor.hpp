#pragma once

#include "alethia/services/ports.hpp"

namespace alethia::adapters {

class PopplerPdfExtractor final : public services::IPdfExtractor {
public:
    [[nodiscard]] services::ExtractedDocument extract(
        const std::filesystem::path& pdf_path,
        bool allow_ocr) const override;
};

} // namespace alethia::adapters
