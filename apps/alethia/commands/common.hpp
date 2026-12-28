#pragma once

#include <CLI/CLI.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace alethia::cli {

inline constexpr int kExitOk = 0;
inline constexpr int kExitRuntimeError = 1;
inline constexpr int kExitUsageError = 2;

struct GlobalContext {
    std::filesystem::path index_dir = ".alethia";
    bool json = false;
};

inline std::string json_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
            case '"': out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

void register_index_command(CLI::App& app, GlobalContext& ctx, int& exit_code);
void register_search_command(CLI::App& app, GlobalContext& ctx, int& exit_code);
void register_status_command(CLI::App& app, GlobalContext& ctx, int& exit_code);
void register_eval_command(CLI::App& app, GlobalContext& ctx, int& exit_code);

} // namespace alethia::cli
