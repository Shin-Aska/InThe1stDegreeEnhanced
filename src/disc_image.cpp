// SPDX-License-Identifier: GPL-3.0-only
#include "disc_image.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <utility>

namespace disc {
namespace {

constexpr std::uint64_t raw_sector_size = 2352;
constexpr std::uint64_t payload_size = 2048;
constexpr std::uint64_t payload_offset_in_sector = 16;
constexpr std::uint64_t first_volume_descriptor = 16;

std::string upper_ascii(std::string_view text)
{
    std::string result(text);
    for (char& character : result) {
        if (character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - 'a' + 'A');
        }
    }
    return result;
}

std::string_view next_token(std::string_view& line)
{
    constexpr std::string_view whitespace = " \t\r";
    const auto start = line.find_first_not_of(whitespace);
    if (start == std::string_view::npos) {
        line = {};
        return {};
    }
    line.remove_prefix(start);
    if (line.front() == '"') {
        const auto end = line.find('"', 1);
        if (end == std::string_view::npos) {
            throw std::runtime_error("Unclosed quote in CUE sheet");
        }
        const auto token = line.substr(1, end - 1);
        line.remove_prefix(end + 1);
        return token;
    }

    const auto length = std::min(line.find_first_of(whitespace), line.size());
    const auto token = line.substr(0, length);
    line.remove_prefix(length);
    return token;
}

std::uint64_t track_sector(std::string_view time)
{
    if (time.size() != 8 || time[2] != ':' || time[5] != ':') {
        throw std::runtime_error("CUE INDEX time must use MM:SS:FF");
    }

    std::array<unsigned, 3> fields{};
    for (std::size_t index = 0; index < fields.size(); ++index) {
        const auto* first = time.data() + index * 3;
        const auto [end, error] = std::from_chars(first, first + 2, fields[index]);
        if (error != std::errc{} || end != first + 2) {
            throw std::runtime_error("CUE INDEX time must use MM:SS:FF");
        }
    }
    if (fields[1] >= 60 || fields[2] >= 75) {
        throw std::runtime_error("CUE INDEX seconds or frames are out of range");
    }
    return (fields[0] * 60 + fields[1]) * 75 + fields[2];
}

struct Track {
    std::filesystem::path image_path;
    std::uint64_t start_sector = 0;
    std::uint64_t sector_size = payload_size;
};

bool is_track_one(std::string_view token)
{
    return token == "1" || token == "01";
}

Track read_cue(const std::filesystem::path& path)
{
    std::ifstream cue(path, std::ios::binary);
    if (!cue) {
        throw std::runtime_error("Could not open the CUE sheet");
    }

    Track track;
    bool track_seen = false;
    bool index_seen = false;
    std::size_t line_number = 0;
    for (std::string text; std::getline(cue, text);) {
        ++line_number;
        std::string_view line(text);
        if (line_number == 1 && line.starts_with("\xef\xbb\xbf")) {
            line.remove_prefix(3);
        }

        try {
            const auto directive = upper_ascii(next_token(line));
            if (directive.empty() || directive == "REM" || directive == "TITLE" ||
                directive == "PERFORMER" || directive == "CATALOG" || directive == "SONGWRITER") {
                continue;
            }
            if (directive == "FILE") {
                const auto filename = next_token(line);
                const auto type = upper_ascii(next_token(line));
                if (!track.image_path.empty() || filename.empty() || type != "BINARY") {
                    throw std::runtime_error("Expected one FILE of type BINARY");
                }
                track.image_path = path.parent_path() /
                    std::filesystem::path(std::u8string(filename.begin(), filename.end()));
            } else if (directive == "TRACK") {
                const auto number = next_token(line);
                const auto type = upper_ascii(next_token(line));
                if (track.image_path.empty() || track_seen || !is_track_one(number) ||
                    (type != "MODE1/2352" && type != "MODE1/2048")) {
                    throw std::runtime_error("Expected one TRACK 01 MODE1/2352 or MODE1/2048 after FILE");
                }
                track.sector_size = type == "MODE1/2352" ? raw_sector_size : payload_size;
                track_seen = true;
            } else if (directive == "INDEX") {
                const auto number = next_token(line);
                const auto time = next_token(line);
                if (!track_seen || index_seen || !is_track_one(number)) {
                    throw std::runtime_error("Expected one INDEX 01 after TRACK");
                }
                track.start_sector = track_sector(time);
                index_seen = true;
            } else {
                throw std::runtime_error("Unsupported CUE directive " + directive);
            }
            if (!next_token(line).empty()) {
                throw std::runtime_error("Unexpected text after " + directive);
            }
        } catch (const std::exception& error) {
            throw std::runtime_error("CUE line " + std::to_string(line_number) + ": " + error.what());
        }
    }
    if (!cue.eof()) {
        throw std::runtime_error("Could not read the CUE sheet");
    }
    if (!index_seen) {
        throw std::runtime_error("The CUE sheet must contain FILE, TRACK, and INDEX 01");
    }
    return track;
}

std::string path_text(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

std::ifstream open_image(const std::filesystem::path& path)
{
    std::ifstream image(path, std::ios::binary);
    if (!image) {
        throw std::runtime_error("Could not open image " + path_text(path));
    }
    return image;
}

void read_payload(std::ifstream& image, std::uint64_t sector_size, std::uint64_t payload_offset,
                  std::span<std::byte> destination)
{
    while (!destination.empty()) {
        // ISO payloads are contiguous. Raw Mode 1 sectors wrap each block in a header and trailer.
        auto physical = payload_offset;
        auto count = destination.size();
        if (sector_size == raw_sector_size) {
            const auto within_sector = payload_offset % payload_size;
            count = std::min<std::size_t>(count, payload_size - within_sector);
            physical = (payload_offset / payload_size) * sector_size + payload_offset_in_sector + within_sector;
        }
        image.seekg(static_cast<std::streamoff>(physical));
        image.read(reinterpret_cast<char*>(destination.data()), static_cast<std::streamsize>(count));
        if (!image) {
            throw std::runtime_error("Could not read image sector " + std::to_string(payload_offset / payload_size));
        }
        destination = destination.subspan(count);
        payload_offset += count;
    }
}

unsigned value(std::byte byte)
{
    return std::to_integer<unsigned>(byte);
}

std::uint32_t both_endian(const std::byte* bytes, unsigned width)
{
    std::uint32_t little = 0;
    std::uint32_t big = 0;
    for (unsigned index = 0; index < width; ++index) {
        little |= value(bytes[index]) << (8 * index);
        big = (big << 8) | value(bytes[width + index]);
    }
    if (little != big) {
        throw std::runtime_error("Inconsistent byte order fields in ISO 9660 data");
    }
    return little;
}

std::string_view visible_name(std::string_view name)
{
    const auto version = name.rfind(';');
    if (version != std::string_view::npos && version + 1 < name.size() &&
        name.find_first_not_of("0123456789", version + 1) == std::string_view::npos) {
        name = name.substr(0, version);
    }
    if (name.size() > 1 && name.ends_with('.')) {
        name.remove_suffix(1);
    }
    return name;
}

} // namespace

File::File(const Image& image, std::uint64_t payload_offset, std::uint64_t size)
    : image_(open_image(image.image_path())), sector_size_(image.sector_size()), payload_offset_(payload_offset), size_(size)
{
}

std::size_t File::read(std::span<std::byte> destination)
{
    const auto remaining = size_ - position_;
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(destination.size(), remaining));
    read_payload(image_, sector_size_, payload_offset_ + position_, destination.first(count));
    position_ += count;
    return count;
}

void File::seek(std::uint64_t position)
{
    if (position > size_) {
        throw std::out_of_range("Seek is past the end of the disc file");
    }
    position_ = position;
}

Image::Image(const std::filesystem::path& disc_path)
{
    const auto path = std::filesystem::absolute(disc_path);
    auto track = upper_ascii(path_text(path.extension())) == ".ISO" ? Track{path} : read_cue(path);
    image_path_ = std::move(track.image_path);
    track_start_ = track.start_sector;
    sector_size_ = track.sector_size;
    image_ = open_image(image_path_);

    const auto size = std::filesystem::file_size(image_path_);
    if (size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamoff>::max()) ||
        size % sector_size_ != 0) {
        throw std::runtime_error(sector_size_ == raw_sector_size
            ? "Image size is out of range or ends in an incomplete raw sector"
            : "ISO image size is out of range or ends in an incomplete 2,048-byte block");
    }
    const auto sectors = size / sector_size_;
    if (sectors <= track_start_ + first_volume_descriptor) {
        throw std::runtime_error("Image ends before the ISO 9660 volume descriptors");
    }

    std::array<std::byte, payload_size> block{};
    const auto track_blocks = sectors - track_start_;
    for (auto lba = first_volume_descriptor; lba < track_blocks; ++lba) {
        read_payload(image_, sector_size_, (track_start_ + lba) * payload_size, block);
        const std::string_view id(reinterpret_cast<const char*>(block.data() + 1), 5);
        if (id != "CD001" || value(block[6]) != 1) {
            throw std::runtime_error("Invalid ISO 9660 volume descriptor at block " + std::to_string(lba));
        }
        const auto type = value(block[0]);
        if (type == 255) {
            break;
        }
        if (type != 1) {
            continue;
        }

        block_count_ = both_endian(block.data() + 80, 4);
        if (block_count_ <= lba || block_count_ > track_blocks) {
            throw std::runtime_error("ISO 9660 volume size is out of range for the image");
        }
        if (both_endian(block.data() + 128, 2) != payload_size) {
            throw std::runtime_error("Expected 2,048-byte ISO 9660 logical blocks");
        }

        volume_label_.assign(reinterpret_cast<const char*>(block.data() + 40), 32);
        while (!volume_label_.empty() && (volume_label_.back() == ' ' || volume_label_.back() == '\0')) {
            volume_label_.pop_back();
        }
        root_ = parse_record(std::span(block).subspan(156, 34));
        if (!root_.entry.is_directory) {
            throw std::runtime_error("ISO 9660 root record is not a directory");
        }
        return;
    }
    throw std::runtime_error("Image is missing an ISO 9660 primary volume descriptor");
}

Image::Record Image::parse_record(std::span<const std::byte> bytes) const
{
    const auto length = value(bytes[0]);
    if (length < 34 || length > bytes.size()) {
        throw std::runtime_error("Invalid ISO 9660 directory record length");
    }
    const auto name_length = value(bytes[32]);
    if (name_length == 0 || name_length > length - 33) {
        throw std::runtime_error("Invalid ISO 9660 file identifier length");
    }
    const auto flags = value(bytes[25]);
    if ((flags & 0x80) != 0 || value(bytes[26]) != 0 || value(bytes[27]) != 0) {
        throw std::runtime_error("Unsupported interleaved or multi-extent ISO 9660 record");
    }

    const auto block = static_cast<std::uint64_t>(both_endian(bytes.data() + 2, 4)) + value(bytes[1]);
    const auto size = both_endian(bytes.data() + 10, 4);
    if (block > block_count_ || size > (block_count_ - block) * payload_size) {
        throw std::runtime_error("ISO 9660 file extent is outside the volume");
    }
    const auto* name = reinterpret_cast<const char*>(bytes.data() + 33);
    return {{std::string(name, name_length), size, (flags & 0x02) != 0}, block};
}

std::vector<Image::Record> Image::read_directory(const Record& directory)
{
    if (!directory.entry.is_directory) {
        throw std::runtime_error("Path is not a directory");
    }

    std::vector<Record> records;
    std::array<std::byte, payload_size> block{};
    const auto start = (track_start_ + directory.first_block) * payload_size;
    for (std::uint64_t offset = 0; offset < directory.entry.size; offset += payload_size) {
        const auto count = static_cast<std::size_t>(
            std::min(payload_size, directory.entry.size - offset));
        auto remaining = std::span(block).first(count);
        read_payload(image_, sector_size_, start + offset, remaining);

        while (!remaining.empty() && remaining.front() != std::byte{0}) {
            auto record = parse_record(remaining);
            remaining = remaining.subspan(value(remaining.front()));
            const auto& name = record.entry.name;
            // ISO 9660 uses identifiers 0 and 1 for the current and parent directories.
            if (name.size() != 1 || (name[0] != '\0' && name[0] != '\1')) {
                records.push_back(std::move(record));
            }
        }
    }
    return records;
}

Image::Record Image::find(std::string_view path)
{
    auto current = root_;
    constexpr std::string_view separators = "/\\";
    while (!path.empty()) {
        const auto length = std::min(path.find_first_of(separators), path.size());
        const auto component = path.substr(0, length);
        path.remove_prefix(length + (length < path.size() ? 1 : 0));
        if (component.empty() || component == ".") {
            continue;
        }
        if (component == "..") {
            throw std::runtime_error("Parent traversal is unsupported in disc paths");
        }

        const auto records = read_directory(current);
        const auto wanted = upper_ascii(component);
        const auto match = std::find_if(records.begin(), records.end(), [&wanted](const Record& record) {
            const auto& name = record.entry.name;
            return upper_ascii(name) == wanted || upper_ascii(visible_name(name)) == wanted;
        });
        if (match == records.end()) {
            throw std::runtime_error("ISO 9660 path component not found: " + std::string(component));
        }
        current = *match;
    }
    return current;
}

std::vector<Entry> Image::list(std::string_view path)
{
    auto records = read_directory(find(path));
    std::vector<Entry> entries;
    entries.reserve(records.size());
    for (auto& record : records) {
        auto& entry = record.entry;
        entry.name.resize(visible_name(entry.name).size());
        entries.push_back(std::move(entry));
    }
    return entries;
}

File Image::open_file(std::string_view path)
{
    const auto record = find(path);
    if (record.entry.is_directory) {
        throw std::runtime_error("Path is a directory");
    }
    return File(*this, (track_start_ + record.first_block) * payload_size, record.entry.size);
}

} // namespace disc
