// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace disc {

struct Entry {
    std::string name;
    std::uint64_t size;
    bool is_directory;
};

class Image;

class File {
public:
    [[nodiscard]] std::uint64_t size() const { return size_; }
    [[nodiscard]] std::uint64_t position() const { return position_; }
    std::size_t read(std::span<std::byte> destination);
    void seek(std::uint64_t position);

private:
    friend class Image;
    File(const Image& image, std::uint64_t payload_offset, std::uint64_t size);

    std::ifstream image_;
    std::uint64_t sector_size_;
    std::uint64_t payload_offset_;
    std::uint64_t size_;
    std::uint64_t position_ = 0;
};

class Image {
public:
    explicit Image(const std::filesystem::path& disc_path);

    [[nodiscard]] const std::string& volume_label() const { return volume_label_; }
    [[nodiscard]] const std::filesystem::path& image_path() const { return image_path_; }
    [[nodiscard]] std::uint64_t sector_size() const { return sector_size_; }
    [[nodiscard]] std::uint64_t block_count() const { return block_count_; }

    [[nodiscard]] std::vector<Entry> list(std::string_view path);
    [[nodiscard]] File open_file(std::string_view path);

private:
    struct Record {
        Entry entry;
        std::uint64_t first_block;
    };

    [[nodiscard]] Record parse_record(std::span<const std::byte> bytes) const;
    [[nodiscard]] std::vector<Record> read_directory(const Record& directory);
    [[nodiscard]] Record find(std::string_view path);

    std::filesystem::path image_path_;
    std::ifstream image_;
    std::uint64_t sector_size_;
    std::uint64_t track_start_ = 0;
    std::uint64_t block_count_ = 0;
    std::string volume_label_;
    Record root_{};
};

} // namespace disc
