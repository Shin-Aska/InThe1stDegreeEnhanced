// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <filesystem>
#include <string>

namespace storage {

// Write beside the destination so a failed write leaves the previous file intact.
struct SaveStage {
    explicit SaveStage(const std::filesystem::path& target)
    {
        for (unsigned suffix = 0;; ++suffix) {
            directory = target;
            directory += ".stage-" + std::to_string(suffix);
            std::error_code error;
            if (std::filesystem::create_directory(directory, error)) break;
            if (error && error != std::errc::file_exists)
                throw std::filesystem::filesystem_error("Could not stage the save", directory, error);
        }
    }

    SaveStage(const SaveStage&) = delete;
    SaveStage& operator=(const SaveStage&) = delete;

    ~SaveStage()
    {
        std::error_code ignored;
        std::filesystem::remove(directory / "save", ignored);
        std::filesystem::remove(directory, ignored);
    }

    std::filesystem::path directory;
};
} // namespace storage
