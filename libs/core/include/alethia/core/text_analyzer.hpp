#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace alethia::core {

enum class StemmerLanguage {
    None,
    French,
    English,
    /// Applies English stemming only if French stemmer leaves token unchanged,
    /// or uses French primary + English fallback for mixed FR/EN collections.
    FrenchEnglish
};

struct AnalyzerConfig {
    bool remove_stop_words = true;
    bool fold_accents = true;
    StemmerLanguage stemmer = StemmerLanguage::FrenchEnglish;
    std::size_t min_token_length = 2;
};

/// Deterministic, zero-I/O lexical analyzer shared identically by documents and queries.
class TextAnalyzer {
public:
    explicit TextAnalyzer(AnalyzerConfig config = {});

    /// Analyzes UTF-8 text into normalized, stop-word-filtered, stemmed tokens.
    [[nodiscard]] std::vector<std::string> analyze(std::string_view text) const;

    [[nodiscard]] const AnalyzerConfig& config() const noexcept { return config_; }

    /// Normalizes a string (lowercasing and optional accent folding) for exact title matching.
    [[nodiscard]] static std::string normalize_for_matching(std::string_view text, bool fold_accents = true);

private:
    AnalyzerConfig config_;
};

} // namespace alethia::core
