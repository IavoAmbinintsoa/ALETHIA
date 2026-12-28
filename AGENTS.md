# Alethia — Repository & Engineering Guidelines

## Project Overview
**Alethia** is a single-executable C++20 command-line search engine for local PDF collections, combining TF-IDF lexical relevance with query-personalized sparse PageRank.

- CLI binary: `alethia`
- Index directory: `.alethia/`
- C++ namespace: `alethia`

## Sources of Truth
1. Explicit task specifications / user requirements.
2. Architecture documentation in `docs/adr/`.
3. Mathematical paper in `docs/adr/pagerank_search_engine-2.pdf` (authoritative for all formulas and algorithms).
4. Do not modify existing files in `docs/`.

## Technical Constraints
- **Language & Build**: C++20, CMake, and vcpkg. Single CLI executable only — no server, no network API, no Docker, no Python code.
- **Layered Architecture** (each library is a dedicated CMake target):
  - `libs/core` (`alethia_core`): Pure computation, zero I/O, depends on no other internal library.
  - `libs/services` (`alethia_services`): Use cases and abstract repository/extractor/store interfaces.
  - `libs/adapters` (`alethia_adapters`): Poppler-cpp PDF extraction (with optional external `ocrmypdf`), SQLite catalog, versioned binary index read via `mmap`, atomic publication via `.alethia/CURRENT`.
  - `apps/alethia` (`alethia`): CLI11 entry point and commands (`index`, `search`, `status`, `eval`).
- **Approved Dependencies**: `CLI11`, `SQLite3`, `poppler-cpp`, `Snowball` (`libstemmer`), `GoogleTest`. Any additional dependency must be explicitly justified.
- **Algorithmic Invariants**:
  - Never construct the dense Google matrix $G$; always execute sparse personalized PageRank (Algorithm 2).
  - Queries must pass through the exact same text analyzer (tokenization, normalization, stop-word removal, stemming) as documents.
  - Do not introduce unrequested approximations or premature optimizations (e.g., $z_t$ cache, postings truncation, approximate kNN).

## CLI & Output Conventions
- Results go to `stdout`; diagnostics, progress, and errors go to `stderr`.
- Exit codes: `0` (success), `1` (runtime / operational error), `2` (CLI usage / argument error).

## Working Rules
- Compile cleanly with zero warnings (`-Wall -Wextra -Wpedantic` on GCC/Clang, `/W4` on MSVC).
- Run all unit and integration tests after every milestone and verify real output before committing.
- Never claim a test passes without running it, and never weaken assertions to force a pass.
- Ask before destructive operations or system-wide package installations.
- Write all code, comments, and commit messages in English (user-facing documentation such as `README.md` follows project specification).
