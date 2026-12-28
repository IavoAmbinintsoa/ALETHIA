#include "alethia/adapters/poppler_pdf_extractor.hpp"

#include <poppler/cpp/poppler-document.h>
#include <poppler/cpp/poppler-page.h>

#include <cctype>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace alethia::adapters {
namespace {

std::string trim(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])) != 0) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])) != 0) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string ustring_to_utf8(const poppler::ustring& ustr) {
    const poppler::byte_array bytes = ustr.to_utf8();
    return std::string(bytes.begin(), bytes.end());
}

std::size_t count_non_whitespace(const std::vector<services::ExtractedPage>& pages) {
    std::size_t count = 0;
    for (const auto& p : pages) {
        for (unsigned char ch : p.text) {
            if (std::isspace(ch) == 0) {
                ++count;
            }
        }
    }
    return count;
}

services::ExtractedDocument extract_with_poppler(const std::filesystem::path& pdf_path) {
    std::unique_ptr<poppler::document> doc(poppler::document::load_from_file(pdf_path.string()));
    if (!doc) {
        throw std::runtime_error("Failed to open PDF with poppler-cpp: " + pdf_path.string());
    }
    if (doc->is_locked()) {
        throw std::runtime_error("PDF is password-protected: " + pdf_path.string());
    }

    services::ExtractedDocument out;
    out.path = pdf_path.string();
    out.title = trim(ustring_to_utf8(doc->get_title()));
    if (out.title.empty()) {
        out.title = trim(ustring_to_utf8(doc->info_key("Title")));
    }

    const int page_count = doc->pages();
    out.pages.reserve(page_count > 0 ? static_cast<std::size_t>(page_count) : 0U);
    for (int i = 0; i < page_count; ++i) {
        std::unique_ptr<poppler::page> page(doc->create_page(i));
        std::string page_text;
        if (page) {
            page_text = ustring_to_utf8(page->text());
        }
        out.pages.push_back(services::ExtractedPage{
            static_cast<std::uint32_t>(i + 1),
            std::move(page_text),
        });
    }

    return out;
}

bool run_ocrmypdf(const std::filesystem::path& input_pdf, const std::filesystem::path& output_pdf) {
    const pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid == 0) {
        std::string prog = "ocrmypdf";
        std::string quiet = "--quiet";
        std::string skip = "--skip-text";
        std::string in_arg = input_pdf.string();
        std::string out_arg = output_pdf.string();
        char* argv[] = {
            prog.data(),
            quiet.data(),
            skip.data(),
            in_arg.data(),
            out_arg.data(),
            nullptr,
        };
        ::execvp(prog.c_str(), argv);
        ::_exit(127);
    }

    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

} // namespace

services::ExtractedDocument PopplerPdfExtractor::extract(
    const std::filesystem::path& pdf_path,
    bool allow_ocr) const {
    services::ExtractedDocument doc = extract_with_poppler(pdf_path);

    if (allow_ocr && !doc.pages.empty() && count_non_whitespace(doc.pages) < 20) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path tmp_ocr =
            std::filesystem::temp_directory_path() /
            ("alethia_ocr_" + std::to_string(static_cast<long>(::getpid())) + "_" +
             std::to_string(stamp) + ".pdf");

        if (run_ocrmypdf(pdf_path, tmp_ocr) && std::filesystem::exists(tmp_ocr)) {
            try {
                services::ExtractedDocument ocr_doc = extract_with_poppler(tmp_ocr);
                if (count_non_whitespace(ocr_doc.pages) > count_non_whitespace(doc.pages)) {
                    ocr_doc.path = doc.path;
                    if (ocr_doc.title.empty()) {
                        ocr_doc.title = doc.title;
                    }
                    ocr_doc.used_ocr = true;
                    doc = std::move(ocr_doc);
                }
            } catch (...) {
                // Keep original Poppler extraction if OCR output could not be parsed.
            }
        }
        std::error_code ec;
        std::filesystem::remove(tmp_ocr, ec);
    }

    return doc;
}

} // namespace alethia::adapters
