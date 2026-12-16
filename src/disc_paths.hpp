// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace cue {

// Standard names in the other disc's folder, with its format first.
[[nodiscard]] std::vector<std::filesystem::path> neighboring_discs(
    const std::filesystem::path& existing, std::uint16_t number);

// Per-user locations, independent of the discs required by a particular save.
struct DiscPaths {
    std::filesystem::path first;
    std::filesystem::path second;

    bool operator==(const DiscPaths&) const = default;
    static DiscPaths load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
};

} // namespace cue
