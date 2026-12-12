// SPDX-License-Identifier: GPL-3.0-only
#include "quicktime_edits.hpp"

#include <array>
#include <cstring>

namespace cue {
namespace {

using Bytes = std::span<const std::byte>;

std::uint32_t number(Bytes bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (auto b : bytes.subspan(offset, 4)) value = (value << 8) | std::to_integer<unsigned>(b);
    return value;
}

bool tag(Bytes bytes, std::size_t offset, const char (&name)[5])
{
    return bytes.size() >= offset + 4 && std::memcmp(bytes.data() + offset, name, 4) == 0;
}

Bytes take(Bytes& parent, const char (&name)[5])
{
    while (parent.size() >= 8) {
        const auto length = number(parent, 0);
        if (length < 8 || length > parent.size()) break;
        const auto atom = parent.first(length);
        parent = parent.subspan(length);
        if (tag(atom, 4, name)) return atom.subspan(8);
    }
    return {};
}

Bytes child(Bytes parent, const char (&name)[5]) { return take(parent, name); }

bool track_edits(Bytes track, MovieEdits& movie)
{
    const auto media = child(track, "mdia");
    const auto info = child(media, "mdhd");
    const auto handler = child(media, "hdlr");
    const auto list = child(child(track, "edts"), "elst");
    if (info.size() < 20 || info[0] != std::byte{} || list.size() < 8 || list[0] != std::byte{}) return false;
    const auto rate = number(info, 12);
    const auto count = number(list, 4);
    if (!count || count > movie.max_edits || list.size() != 8 + count * 12) return false;
    const bool video = tag(handler, 8, "vide");
    if (video) {
        if (rate != movie.rate) return false;
    } else {
        if (!tag(handler, 8, "soun") || rate < 8000 || rate > 48000) return false;
        const auto desc = child(child(child(media, "minf"), "stbl"), "stsd");
        if (desc.size() < 36 || number(desc, 4) != 1 ||
            (!tag(desc, 12, "raw ") && !tag(desc, 12, "twos")) || number(desc, 32) != 0x00010008) return false;
        movie.sample_rate = static_cast<int>(rate);
    }
    auto& edits = video ? movie.video : movie.audio;
    if (!edits.empty()) return false;
    std::int64_t clock = 0;
    for (std::size_t pos = 8; pos < list.size(); pos += 12) {
        const auto ticks = number(list, pos);
        const auto start = static_cast<std::int32_t>(number(list, pos + 4));
        if (!ticks || clock + ticks > movie.duration || number(list, pos + 8) != 0x10000 ||
            start < (video ? 0 : -1) || start >= std::int64_t(number(info, 16))) return false;
        edits.push_back({clock, clock + ticks, start});
        clock += ticks;
    }
    return !video || clock == movie.duration;
}

} // namespace

std::optional<MovieEdits> read_movie_edits(disc::File& source, std::uint64_t& bytes_read)
{
    // Only the mdat header and the small moov at the end of each disc file
    // are needed. The movie data itself remains streamed through AVIO.
    std::array<std::byte, 8> atom;
    const auto header = [&] {
        const auto count = source.read(atom);
        bytes_read += count;
        return count == atom.size();
    };
    if (!header() || !tag(atom, 4, "mdat")) return {};
    const auto offset = number(atom, 0);
    if (offset < 8 || offset > source.size()) return {};
    source.seek(offset);
    if (!header() || !tag(atom, 4, "moov")) return {};
    const auto size = number(atom, 0);
    if (size <= 8 || size > 1024 * 1024 || size > source.size() - offset) return {};
    std::vector<std::byte> data(size - 8);
    const auto count = source.read(data);
    bytes_read += count;
    if (count != data.size()) return {};
    const auto info = child(data, "mvhd");
    if (info.size() < 20 || info[0] != std::byte{} || number(info, 12) != MovieEdits::rate) return {};
    MovieEdits movie;
    movie.duration = number(info, 16);
    if (!movie.duration || movie.duration > 600 * movie.rate) return {};
    Bytes rest = data;
    while (true) {
        const auto track = take(rest, "trak");
        if (track.empty()) break;
        if (!track_edits(track, movie)) return {};
    }
    if (movie.video.empty() || movie.audio.empty()) return {};
    return movie;
}

} // namespace cue
