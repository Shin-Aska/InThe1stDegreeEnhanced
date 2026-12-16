// SPDX-License-Identifier: GPL-3.0-only
#include "disc_image.hpp"
#include "sha256.hpp"

#include <array>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

void usage(std::ostream& output)
{
    output << "Usage:\n"
           << "  disc-inspect info <disc.cue|disc.iso>\n"
           << "  disc-inspect list <disc.cue|disc.iso> [directory]\n"
           << "  disc-inspect hash <disc.cue|disc.iso> <file>\n";
}

std::string utf8_text(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

template <typename Character>
int run(int argc, Character** argv)
{
    const auto command = argc > 1 ? utf8_text(argv[1]) : std::string{};
    if (argc == 2 && (command == "--help" || command == "-h")) {
        usage(std::cout);
        return 0;
    }

    const bool info = command == "info" && argc == 3;
    const bool list = command == "list" && (argc == 3 || argc == 4);
    const bool hash = command == "hash" && argc == 4;
    if (!info && !list && !hash) {
        usage(std::cerr);
        return 2;
    }

    const std::filesystem::path disc_path(argv[2]);
    const auto path = argc == 4 ? utf8_text(argv[3]) : std::string{};
    try {
        disc::Image image(disc_path);
        if (info) {
            std::cout << "Volume: " << image.volume_label() << '\n'
                      << "Image: " << utf8_text(image.image_path()) << '\n'
                      << "Track: MODE1/" << image.sector_size() << '\n'
                      << "ISO 9660 blocks: " << image.block_count() << '\n';
        } else if (list) {
            for (const auto& entry : image.list(path)) {
                if (entry.is_directory) {
                    std::cout << "DIR\t-\t";
                } else {
                    std::cout << "FILE\t" << entry.size << '\t';
                }
                std::cout << entry.name << '\n';
            }
        } else {
            auto file = image.open_file(path);
            Sha256 sha256;
            std::array<std::byte, 65536> buffer{};
            while (const auto count = file.read(buffer)) {
                sha256.update(std::span(buffer).first(count));
            }
            std::cout << sha256.hex_digest() << "  " << path << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "disc-inspect: " << utf8_text(disc_path);
        if (!path.empty()) {
            std::cerr << " [" << path << ']';
        }
        std::cerr << ": " << error.what() << '\n';
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    return run(argc, argv);
}
