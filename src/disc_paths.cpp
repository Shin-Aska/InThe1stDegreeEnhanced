// SPDX-License-Identifier: GPL-3.0-only
#include "disc_paths.hpp"
#include "save_stage.hpp"

#include <SDL3/SDL.h>

#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cue {
namespace fs = std::filesystem;

std::vector<fs::path> neighboring_discs(const fs::path& existing, std::uint16_t number)
{
    const auto lowercase = [](std::u8string name) {
        for (auto& c : name) {
            if (c >= u8'A' && c <= u8'Z') c += u8'a' - u8'A';
        }
        return name;
    };
    const auto preferred = lowercase(existing.extension().u8string());
    const auto stem = number == 1 ? u8"1stdegree1" : u8"1stdegree2";
    std::vector<fs::path> matches;
    std::error_code error;
    for (auto entry = fs::directory_iterator(existing.parent_path(), error);
         !error && entry != fs::directory_iterator{}; entry.increment(error)) {
        const auto& path = entry->path();
        if (lowercase(path.stem().u8string()) != stem) continue;
        const auto extension = lowercase(path.extension().u8string());
        if ((extension == u8".cue" || extension == u8".iso") && entry->is_regular_file(error)) {
            if (extension == preferred) matches.insert(matches.begin(), path);
            else matches.push_back(path);
        }
    }
    return matches;
}

DiscPaths DiscPaths::load(const fs::path& file)
{
    DiscPaths paths;
    if (file.empty()) return paths;
    std::ifstream input(file, std::ios::binary);
    for (std::string line; std::getline(input, line);) {
        if (line.ends_with('\r')) line.pop_back();
        const std::string_view entry(line);
        if (!entry.starts_with("disc1=") && !entry.starts_with("disc2=")) continue;
        const auto value = entry.substr(6);
        if (value.empty() || value.find('\0') != value.npos) continue;
        try {
            fs::path path(std::u8string(value.begin(), value.end()));
            if (path.is_absolute()) (entry[4] == '1' ? paths.first : paths.second) = std::move(path);
        } catch (const std::system_error&) {
            // A malformed entry should not hide the other disc.
        }
    }
    return paths;
}

void DiscPaths::save(const fs::path& file) const
{
    if (file.empty()) return;
    try {
        const storage::SaveStage stage(file);
        const auto temporary = stage.directory / "save";
        std::ofstream output(temporary, std::ios::binary);
        const auto write = [&](const char* key, const fs::path& path) {
            if (path.empty()) return;
            const auto bytes = path.u8string();
            if (bytes.find_first_of(u8"\r\n") != bytes.npos)
                throw std::runtime_error("Cannot save a disc path containing a newline");
            output << key << std::string(bytes.begin(), bytes.end()) << '\n';
        };
        write("disc1=", first);
        write("disc2=", second);
        output.close();
        if (!output) throw std::runtime_error("Could not write disc locations");
        fs::rename(temporary, file);
    } catch (const std::exception& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not save disc locations: %s", error.what());
    }
}

} // namespace cue
