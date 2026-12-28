#include "alethia/core/text_analyzer.hpp"

#include <libstemmer.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace alethia::core {
namespace {

struct StemmerDeleter {
    void operator()(sb_stemmer* s) const noexcept {
        if (s != nullptr) {
            sb_stemmer_delete(s);
        }
    }
};

using StemmerPtr = std::unique_ptr<sb_stemmer, StemmerDeleter>;

sb_stemmer* get_french_stemmer() {
    thread_local StemmerPtr stemmer(sb_stemmer_new("french", "UTF_8"));
    return stemmer.get();
}

sb_stemmer* get_english_stemmer() {
    thread_local StemmerPtr stemmer(sb_stemmer_new("english", "UTF_8"));
    return stemmer.get();
}

std::string apply_stemmer(sb_stemmer* stemmer, std::string_view token) {
    if (stemmer == nullptr || token.empty()) {
        return std::string(token);
    }
    const sb_symbol* stemmed = sb_stemmer_stem(
        stemmer,
        reinterpret_cast<const sb_symbol*>(token.data()),
        static_cast<int>(token.size()));
    if (stemmed == nullptr) {
        return std::string(token);
    }
    const int len = sb_stemmer_length(stemmer);
    return std::string(reinterpret_cast<const char*>(stemmed), static_cast<std::size_t>(len));
}

// Decodes one UTF-8 codepoint starting at idx, advancing idx.
// Invalid bytes are treated as replacement and skipped safely.
std::uint32_t next_utf8_codepoint(std::string_view s, std::size_t& idx) noexcept {
    const auto b0 = static_cast<unsigned char>(s[idx]);
    if (b0 < 0x80) {
        ++idx;
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && idx + 1 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[idx + 1]);
        if ((b1 & 0xC0) == 0x80) {
            idx += 2;
            return ((b0 & 0x1FU) << 6) | (b1 & 0x3FU);
        }
    } else if ((b0 & 0xF0) == 0xE0 && idx + 2 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[idx + 1]);
        const auto b2 = static_cast<unsigned char>(s[idx + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            idx += 3;
            return ((b0 & 0x0FU) << 12) | ((b1 & 0x3FU) << 6) | (b2 & 0x3FU);
        }
    } else if ((b0 & 0xF8) == 0xF0 && idx + 3 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[idx + 1]);
        const auto b2 = static_cast<unsigned char>(s[idx + 2]);
        const auto b3 = static_cast<unsigned char>(s[idx + 3]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            idx += 4;
            return ((b0 & 0x07U) << 18) | ((b1 & 0x3FU) << 12) | ((b2 & 0x3FU) << 6) | (b3 & 0x3FU);
        }
    }
    ++idx;
    return 0xFFFD;
}

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::uint32_t lowercase_latin_cp(std::uint32_t cp) noexcept {
    if (cp >= 'A' && cp <= 'Z') {
        return cp + ('a' - 'A');
    }
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    if (cp == 0x0152) { // Œ -> œ
        return 0x0153;
    }
    if (cp == 0x0178) { // Ÿ -> ÿ
        return 0x00FF;
    }
    return cp;
}

bool is_combining_diacritic(std::uint32_t cp) noexcept {
    return (cp >= 0x0300 && cp <= 0x036F);
}

bool is_word_codepoint(std::uint32_t cp) noexcept {
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) {
        return true;
    }
    if ((cp >= 0x00E0 && cp <= 0x00F6) || (cp >= 0x00F8 && cp <= 0x00FF)) {
        return true;
    }
    if (cp == 0x0153 || cp == 0x0161 || cp == 0x017E) {
        return true;
    }
    return false;
}

std::string fold_latin_accents(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());
    std::size_t idx = 0;
    while (idx < utf8.size()) {
        const std::uint32_t cp = next_utf8_codepoint(utf8, idx);
        switch (cp) {
            case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5:
                out.push_back('a');
                break;
            case 0x00E6:
                out.append("ae");
                break;
            case 0x00E7:
                out.push_back('c');
                break;
            case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB:
                out.push_back('e');
                break;
            case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF:
                out.push_back('i');
                break;
            case 0x00F1:
                out.push_back('n');
                break;
            case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: case 0x00F8:
                out.push_back('o');
                break;
            case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC:
                out.push_back('u');
                break;
            case 0x00FD: case 0x00FF:
                out.push_back('y');
                break;
            case 0x0153:
                out.append("oe");
                break;
            default:
                append_utf8(out, cp);
                break;
        }
    }
    return out;
}

const std::unordered_set<std::string_view>& stop_words() {
    static const std::unordered_set<std::string_view> words = {
        // French
        "au", "aux", "avec", "ce", "ces", "cet", "cette", "dans", "de", "des", "du",
        "elle", "elles", "en", "et", "etaient", "etais", "etait", "ete", "etre", "eu",
        "il", "ils", "je", "la", "le", "les", "leur", "leurs", "lui", "ma", "mais",
        "me", "meme", "mes", "moi", "mon", "ne", "nos", "notre", "nous", "on", "ou",
        "par", "pas", "plus", "pour", "qu", "que", "quel", "quelle", "quelles", "quels",
        "qui", "quoi", "sa", "sans", "se", "ses", "si", "soi", "son", "sont", "sous",
        "sur", "ta", "te", "tes", "toi", "ton", "tous", "tout", "toute", "toutes",
        "tu", "un", "une", "unes", "uns", "vos", "votre", "vous", "est", "sont", "a",
        "ont", "avait", "avoir", "fait", "faire", "comme", "donc", "or", "ni", "car",
        // English
        "a", "about", "above", "after", "again", "against", "all", "am", "an", "and",
        "any", "are", "as", "at", "be", "because", "been", "before", "being", "below",
        "between", "both", "but", "by", "can", "did", "do", "does", "doing", "down",
        "during", "each", "few", "for", "from", "further", "had", "has", "have",
        "having", "he", "her", "here", "hers", "herself", "him", "himself", "his",
        "how", "i", "if", "in", "into", "is", "it", "its", "itself", "just", "me",
        "more", "most", "my", "myself", "no", "nor", "not", "now", "of", "off", "on",
        "once", "only", "or", "other", "our", "ours", "ourselves", "out", "over",
        "own", "same", "she", "should", "so", "some", "such", "than", "that", "the",
        "their", "theirs", "them", "themselves", "then", "there", "these", "they",
        "this", "those", "through", "to", "too", "under", "until", "up", "very",
        "was", "we", "were", "what", "when", "where", "which", "while", "who",
        "whom", "why", "will", "with", "you", "your", "yours", "yourself", "yourselves"
    };
    return words;
}

} // namespace

TextAnalyzer::TextAnalyzer(AnalyzerConfig config) : config_(config) {}

std::vector<std::string> TextAnalyzer::analyze(std::string_view text) const {
    std::vector<std::string> tokens;
    std::string current;

    auto flush_token = [&]() {
        if (current.empty()) {
            return;
        }
        const std::string folded = fold_latin_accents(current);
        if (folded.size() < config_.min_token_length) {
            current.clear();
            return;
        }
        if (config_.remove_stop_words && stop_words().contains(folded)) {
            current.clear();
            return;
        }

        std::string stemmed = current;
        switch (config_.stemmer) {
            case StemmerLanguage::None:
                break;
            case StemmerLanguage::French:
                stemmed = apply_stemmer(get_french_stemmer(), current);
                break;
            case StemmerLanguage::English:
                stemmed = apply_stemmer(get_english_stemmer(), current);
                break;
            case StemmerLanguage::FrenchEnglish: {
                std::string fr = apply_stemmer(get_french_stemmer(), current);
                if (fr != current) {
                    stemmed = std::move(fr);
                } else {
                    stemmed = apply_stemmer(get_english_stemmer(), current);
                }
                break;
            }
        }

        if (config_.fold_accents) {
            stemmed = fold_latin_accents(stemmed);
        }

        if (stemmed.size() >= config_.min_token_length &&
            (!config_.remove_stop_words || !stop_words().contains(stemmed))) {
            tokens.push_back(std::move(stemmed));
        }
        current.clear();
    };

    std::size_t idx = 0;
    while (idx < text.size()) {
        const std::uint32_t cp = lowercase_latin_cp(next_utf8_codepoint(text, idx));
        if (is_combining_diacritic(cp)) {
            continue;
        }
        if (is_word_codepoint(cp)) {
            append_utf8(current, cp);
        } else {
            flush_token();
        }
    }
    flush_token();

    return tokens;
}

std::string TextAnalyzer::normalize_for_matching(std::string_view text, bool fold_accents) {
    std::string result;
    result.reserve(text.size());
    bool last_was_space = true;

    std::size_t idx = 0;
    while (idx < text.size()) {
        const std::uint32_t cp = lowercase_latin_cp(next_utf8_codepoint(text, idx));
        if (is_combining_diacritic(cp)) {
            continue;
        }
        if (is_word_codepoint(cp)) {
            append_utf8(result, cp);
            last_was_space = false;
        } else if (!last_was_space) {
            result.push_back(' ');
            last_was_space = true;
        }
    }
    if (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    if (fold_accents) {
        return fold_latin_accents(result);
    }
    return result;
}

} // namespace alethia::core
