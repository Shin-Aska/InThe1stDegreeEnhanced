// SPDX-License-Identifier: GPL-3.0-only
#include "mohawk.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace mohawk {
namespace {

using Bytes = std::span<const std::byte>;

Bytes slice(Bytes bytes, std::size_t offset, std::size_t length)
{
    if (offset > bytes.size() || length > bytes.size() - offset) {
        throw std::runtime_error("Truncated Mohawk data");
    }
    return bytes.subspan(offset, length);
}

std::uint8_t value(std::byte byte)
{
    return std::to_integer<std::uint8_t>(byte);
}

std::uint16_t be16(Bytes bytes, std::size_t offset)
{
    const auto data = slice(bytes, offset, 2);
    return static_cast<std::uint16_t>((value(data[0]) << 8) | value(data[1]));
}

std::uint32_t be32(Bytes bytes, std::size_t offset)
{
    return (static_cast<std::uint32_t>(be16(bytes, offset)) << 16) | be16(bytes, offset + 2);
}

std::string_view text(Bytes bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::vector<std::byte> read_range(disc::File& file, std::uint64_t offset, std::size_t size)
{
    file.seek(offset);
    std::vector<std::byte> data(size);
    if (file.read(data) != data.size()) {
        throw std::runtime_error("Truncated Mohawk archive on disc");
    }
    return data;
}

std::vector<std::byte> unpack_bitmap(Bytes packed, std::size_t size)
{
    constexpr std::size_t dictionary_size = 1024;
    constexpr std::size_t dictionary_mask = dictionary_size - 1;
    constexpr std::size_t longest_match = 66;
    std::array<std::byte, dictionary_size> dictionary{};
    std::vector<std::byte> data;
    data.reserve(size);
    std::size_t position = 0;

    const auto emit = [&](std::byte pixel) {
        dictionary[data.size() & dictionary_mask] = pixel;
        data.push_back(pixel);
    };
    while (data.size() < size) {
        const auto literals = value(slice(packed, position++, 1).front());
        for (unsigned bit = 0; bit < 8 && data.size() < size; ++bit) {
            if ((literals & (1u << bit)) != 0) {
                emit(slice(packed, position++, 1).front());
                continue;
            }
            const auto token = be16(packed, position);
            position += 2;
            const auto count = std::min<std::size_t>((token >> 10) + 3, size - data.size());
            const auto source = (token + longest_match) & dictionary_mask;
            for (std::size_t i = 0; i < count; ++i) {
                emit(dictionary[(source + i) & dictionary_mask]);
            }
        }
    }
    return data;
}

} // namespace

Archive::Archive(disc::File file) : file_(std::move(file))
{
    constexpr std::size_t header_size = 28;
    constexpr std::size_t file_record_size = 10;
    const auto header = read_range(file_, 0, header_size);
    if (text(slice(header, 0, 4)) != "MHWK" || text(slice(header, 8, 4)) != "RSRC" ||
        be16(header, 12) != 0x0100) {
        throw std::runtime_error("Expected a Mohawk MHWK/RSRC 1.0 archive");
    }

    const auto directory_offset = be32(header, 20);
    const auto file_table_offset = be16(header, 24);
    const auto file_table_size = be16(header, 26);
    const auto directory_size = static_cast<std::size_t>(file_table_offset) + file_table_size;
    if (directory_offset < header_size || directory_offset > file_.size() ||
        directory_size > file_.size() - directory_offset) {
        throw std::runtime_error("Mohawk directory is outside the archive");
    }
    const auto directory = read_range(file_, directory_offset, directory_size);
    const auto lists = slice(directory, 0, file_table_offset);
    const auto file_table = slice(directory, file_table_offset, file_table_size);
    const auto file_count = be32(file_table, 0);
    if (file_count > (file_table.size() - 4) / file_record_size) {
        throw std::runtime_error("Invalid Mohawk file table size");
    }

    const auto strings_offset = be16(lists, 0);
    const auto type_count = be16(lists, 2);
    const auto types = slice(lists, 4, static_cast<std::size_t>(type_count) * 8);
    for (std::size_t i = 0; i < types.size(); i += 8) {
        const auto type = text(slice(types, i, 4));
        const auto ids_offset = be16(types, i + 4);
        const auto names_offset = be16(types, i + 6);
        const auto names = slice(lists, names_offset + 2, static_cast<std::size_t>(be16(lists, names_offset)) * 4);
        std::vector<std::string_view> names_by_index(file_count);
        for (std::size_t j = 0; j < names.size(); j += 4) {
            const auto index = be16(names, j + 2);
            const auto start = static_cast<std::size_t>(strings_offset) + be16(names, j);
            if (index == 0 || index > file_count || start >= lists.size()) {
                throw std::runtime_error("Invalid Mohawk name entry");
            }
            const auto remainder = text(lists.subspan(start));
            const auto end = remainder.find('\0');
            if (end == std::string_view::npos) {
                throw std::runtime_error("Unterminated Mohawk resource name");
            }
            names_by_index[index - 1] = remainder.substr(0, end);
        }

        const auto ids = slice(lists, ids_offset + 2, static_cast<std::size_t>(be16(lists, ids_offset)) * 4);
        for (std::size_t j = 0; j < ids.size(); j += 4) {
            const auto index = be16(ids, j + 2);
            if (index == 0 || index > file_count) {
                throw std::runtime_error("Invalid Mohawk resource index");
            }
            const auto slot = 4 + (index - 1) * file_record_size;
            const auto offset = be32(file_table, slot);
            const auto size = be16(file_table, slot + 4) |
                (static_cast<std::uint32_t>(value(file_table[slot + 6])) << 16) |
                (static_cast<std::uint32_t>(value(file_table[slot + 7]) & 7u) << 24);
            if (offset < header_size || offset > directory_offset || size > directory_offset - offset) {
                throw std::runtime_error("Mohawk resource is outside the data area");
            }
            resources_.push_back({std::string(type), be16(ids, j), offset, size, std::string(names_by_index[index - 1])});
        }
    }
}

std::vector<std::byte> Archive::read(std::string_view type, std::uint16_t id)
{
    const auto resource = std::ranges::find_if(resources_, [&](const auto& entry) {
        return entry.type == type && entry.id == id;
    });
    if (resource == resources_.end()) {
        throw std::runtime_error("Mohawk resource not found: " + std::string(type) + ':' + std::to_string(id));
    }
    return read_range(file_, resource->offset, resource->size);
}

StillAsset read_still_asset(Bytes bytes)
{
    if (bytes.size() != 30 || be16(bytes, 0) != 20) {
        throw std::runtime_error("Expected a 30-byte single-still ASET record");
    }
    const StillAsset asset{be16(bytes, 14), be16(bytes, 18)};
    if (asset.bitmap == 0 || asset.palette == 0) {
        throw std::runtime_error("The ASET record is missing a bitmap or palette ID");
    }
    return asset;
}

namespace {

constexpr std::size_t movie_segment_size = 76;
constexpr std::size_t movie_segment_stride = 78;
constexpr std::size_t scene_header_size = 10;
constexpr std::size_t backdrop_size = 20;
constexpr std::size_t movie_payload_size = 42;

std::optional<std::string> read_movie_reference(Bytes bytes)
{
    // The fixed filename field stores a disc directory and filename separated by a colon.
    const auto field = text(slice(bytes, 0, 32));
    const auto length = field.find('\0');
    if (length == std::string_view::npos) return std::nullopt;
    const auto name = field.substr(0, length);
    const auto split = name.find(':');
    if (split == std::string_view::npos || split == 0 || !name.ends_with(".MOV")) {
        return std::nullopt;
    }
    auto movie = std::string(name);
    movie[split] = '/';
    return movie;
}

std::optional<MovieAsset> read_movie_payload(StillAsset still, Bytes bytes)
{
    auto movie = read_movie_reference(bytes);
    if (!movie) return std::nullopt;
    // The NIS movies set the last word and use a black matte.
    return MovieAsset{still, std::move(*movie), be16(bytes, 32), be16(bytes, 34), be16(bytes, 40) == 1,
                      be16(bytes, 36)};
}

std::optional<MovieAsset> read_movie_segment(Bytes bytes)
{
    const StillAsset background{be16(bytes, 14), be16(bytes, 18)};
    if (!background.bitmap || !background.palette) return std::nullopt;
    return read_movie_payload(background, bytes.subspan(34));
}

StillAsset read_scene_still(Bytes descriptor)
{
    const StillAsset artwork{be16(descriptor, 4), be16(descriptor, 8)};
    if (!artwork.bitmap || !artwork.palette) throw std::runtime_error("Scene is missing its bitmap or palette");
    return artwork;
}

SceneWait read_scene_wait(std::uint32_t type, std::uint32_t parameter)
{
    if (type == 1 && parameter == 0) return SceneWait::movie;
    if (type == 2 && parameter == 0) return SceneWait::narration;
    if (type == 3) return SceneWait::timer;
    throw std::runtime_error("Unsupported scene ASET transition");
}

} // namespace

std::vector<MovieAsset> read_tape_assets(Bytes bytes)
{
    if (bytes.size() < movie_segment_size || be16(bytes, 0) != bytes.size() - 10 ||
        (bytes.size() - movie_segment_size) % movie_segment_stride != 0) return {};

    std::vector<MovieAsset> tapes;
    for (std::size_t offset = 0; offset < bytes.size(); offset += movie_segment_stride) {
        auto tape = read_movie_segment(slice(bytes, offset, movie_segment_size));
        if (!tape || !std::string_view(tape->movie).substr(0, tape->movie.find('/')).ends_with("TAPES")) return {};
        tapes.push_back(std::move(*tape));
    }
    return tapes;
}

std::vector<MovieAsset> read_movie_sequence(Bytes bytes)
{
    std::vector<MovieAsset> movies;
    for (auto& step : read_scene_sequence(bytes)) {
        if (step.narration || (step.midi && *step.midi != 0) || (!step.movie && !step.layers.empty())) {
            throw std::runtime_error("The ASET is not a movie-only response");
        }
        if (step.movie) movies.push_back(std::move(*step.movie));
    }
    if (movies.empty()) throw std::runtime_error("The ASET has no movie response");
    return movies;
}

std::vector<SceneStep> read_scene_sequence(Bytes bytes)
{
    if (bytes.size() < scene_header_size + 4 || be16(bytes, 0) != bytes.size() - scene_header_size) {
        throw std::runtime_error("Invalid scene ASET length");
    }

    std::vector<SceneStep> steps;
    SceneStep step;
    step.music_variant = be16(bytes, 8);
    for (std::size_t offset = scene_header_size; offset < bytes.size();) {
        switch (be32(bytes, offset)) {
        case 0: {
            const auto descriptor = slice(bytes, offset, backdrop_size);
            step.layers.push_back({read_scene_still(descriptor), be16(descriptor, 10), be16(descriptor, 12),
                be16(descriptor, 18) != 0, 4 - 4 * be16(descriptor, 14)});
            offset += backdrop_size;
            break;
        }
        case 1: {
            if (step.movie || step.narration) throw std::runtime_error("Scene starts multiple media tracks in one step");
            const auto backdrop = std::ranges::find_if(step.layers, [](const auto& layer) { return !layer.overlay; });
            const auto artwork = backdrop == step.layers.end() ? StillAsset{} : backdrop->artwork;
            step.movie = read_movie_payload(artwork, slice(bytes, offset + 4, movie_payload_size));
            if (!step.movie) throw std::runtime_error("Scene is missing its movie path");
            offset += 4 + movie_payload_size;
            break;
        }
        case 2: {
            if (step.movie || step.narration) throw std::runtime_error("Scene starts multiple media tracks in one step");
            const auto wave = be16(bytes, offset + 4);
            if (!wave) throw std::runtime_error("Scene is missing its narration resource");
            step.narration = wave;
            offset += 6;
            break;
        }
        case 3:
            step.milliseconds = be32(bytes, offset + 8);
            step.wait = read_scene_wait(be32(bytes, offset + 4), step.milliseconds);
            steps.emplace_back(std::move(step));
            step = {};
            offset += 12;
            break;
        case 4:
            step.suspend_music = true;
            step.midi = 0;
            offset += 4;
            break;
        case 5:
            step.midi = be16(bytes, offset + 4);
            offset += 6;
            break;
        default:
            throw std::runtime_error("Unsupported scene ASET command");
        }
    }
    // The end of the record waits for media that continued through the last timer.
    if (!step.layers.empty() || step.movie || step.narration || step.midi ||
        (!steps.empty() && steps.back().wait == SceneWait::timer)) {
        steps.emplace_back(std::move(step));
    }
    return steps;
}

namespace {

struct NamedReference {
    std::uint16_t id;
    std::string label;
};

std::string terminated_text(Bytes bytes, std::size_t offset)
{
    if (offset >= bytes.size()) throw std::runtime_error("Missing Mohawk catalog label");
    const auto field = text(bytes.subspan(offset));
    const auto end = field.find('\0');
    if (end == std::string_view::npos || end == 0) throw std::runtime_error("Invalid Mohawk catalog label");
    return std::string(field.substr(0, end));
}

std::vector<std::uint16_t> read_id_list(Bytes bytes)
{
    const auto count = be16(bytes, 0);
    if (bytes.size() != 2 + static_cast<std::size_t>(count) * 2) {
        throw std::runtime_error("Invalid Mohawk resource reference list");
    }
    std::vector<std::uint16_t> ids;
    ids.reserve(count);
    for (std::size_t offset = 2; offset < bytes.size(); offset += 2) ids.push_back(be16(bytes, offset));
    return ids;
}

std::vector<std::uint16_t> read_courtroom_question_sets(Bytes bytes)
{
    std::vector<std::uint16_t> sets;
    for (const auto entry : read_gadget_entries(bytes)) {
        if (entry.condition != 0) throw std::runtime_error("Unsupported courtroom topic condition");
        if (entry.target) sets.push_back(entry.target);
    }
    return sets;
}

NamedReference read_named_reference(Archive& archive, std::string_view type, std::uint16_t id)
{
    const auto entry = archive.read(type, id);
    return {be16(entry, 0), terminated_text(entry, 2)};
}

std::vector<NamedReference> read_office_menu(Archive& shared, std::uint16_t id)
{
    const auto record = shared.read("MENU", id);
    const auto count = be16(record, 24);
    const auto first = be16(record, 26);
    if (record.size() != 28 || static_cast<unsigned>(first) + count > 0x10000u) {
        throw std::runtime_error("Invalid Mohawk office menu");
    }
    std::vector<NamedReference> entries;
    entries.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        entries.push_back(read_named_reference(shared, "MITM", static_cast<std::uint16_t>(first + i)));
    }
    return entries;
}

OfficeCollection read_visits(const NamedReference& item, Archive& assets, std::span<const std::string> movies)
{
    // The three witness menu references 601 through 603 name visit ASETs 100 through 102.
    if (item.id < 601 || item.id > 603) throw std::runtime_error("Invalid witness collection reference");
    const auto visit = assets.read("ASET", static_cast<std::uint16_t>(item.id - 501));
    if (visit.size() != 108 || be16(visit, 0) != 98) throw std::runtime_error("Invalid witness visit record");
    const auto file = terminated_text(slice(visit, 66, 32), 0);
    const auto separator = file.find(':');
    if (separator == std::string::npos || !std::string_view(file).substr(0, separator).ends_with("VISIT")) {
        throw std::runtime_error("The witness visit has no movie directory");
    }
    const auto directory = "MOVIES1/" + file.substr(0, separator) + '/';
    OfficeCollection collection{item.id, item.label, {}};
    for (const auto& movie : movies) {
        if (!movie.starts_with(directory)) continue;
        const auto name = movie.substr(directory.size(), movie.size() - directory.size() - 4);
        collection.clips.push_back({"Visit " + name, movie});
    }
    return collection;
}

OfficeCollection read_tapes(const NamedReference& item, Archive& assets, Archive& shared, std::span<const std::string> movies)
{
    // The tape menu references 501 through 505 correspond to TAPE records starting at 5500.
    if (item.id < 501 || item.id > 505) throw std::runtime_error("Invalid tape collection reference");
    const auto group = shared.read("TAPE", static_cast<std::uint16_t>(item.id + 4999));
    const auto count = be16(group, 32);
    if (group.size() != 34 + static_cast<std::size_t>(count) * 2) throw std::runtime_error("Invalid tape collection");
    OfficeCollection collection{item.id, item.label, {}};
    for (std::size_t i = 0; i < count; ++i) {
        const auto clip = read_named_reference(shared, "CLIP", be16(group, 34 + i * 2));
        const auto tapes = read_tape_assets(assets.read("ASET", clip.id));
        if (tapes.empty()) throw std::runtime_error("Invalid tape ASET:" + std::to_string(clip.id));
        for (std::size_t part = 0; part < tapes.size(); ++part) {
            auto path = "MOVIES1/" + tapes[part].movie;
            if (std::ranges::find(movies, path) == movies.end()) continue;
            auto title = clip.label;
            if (part) title += " (part " + std::to_string(part + 1) + ')';
            collection.clips.push_back({std::move(title), std::move(path), clip.id});
        }
    }
    return collection;
}

} // namespace

OfficeCatalog read_office_catalog(Archive& assets, Archive& shared, std::span<const std::string> movies)
{
    OfficeCatalog office{};
    office.artwork = read_still_asset(assets.read("ASET", 251));
    for (const auto& item : read_office_menu(shared, 100)) office.witnesses.push_back(read_visits(item, assets, movies));
    for (const auto& item : read_office_menu(shared, 110)) office.tapes.push_back(read_tapes(item, assets, shared, movies));
    for (const auto& item : read_office_menu(shared, 120)) {
        // The document references 701 through 711 select bitmap and palette pairs 350 through 360.
        if (item.id < 701 || item.id > 711) throw std::runtime_error("Invalid document reference");
        const auto id = static_cast<std::uint16_t>(item.id - 351);
        office.documents.push_back({item.label, {id, id}});
    }
    return office;
}

std::vector<InterviewWitness> read_interview_witnesses(Archive& shared, InterviewLocation location)
{
    std::vector<InterviewWitness> witnesses;
    for (const auto& resource : shared.resources()) {
        if (resource.type != "WITN") continue;
        const auto witness = shared.read("WITN", resource.id);
        InterviewWitness item{resource.id, terminated_text(witness, 4), {}};
        for (const auto id : read_id_list(shared.read("THST", resource.id))) {
            const auto topic = shared.read("THTR", id);
            std::vector<std::uint16_t> sets;
            if (location == InterviewLocation::courtroom) {
                sets = read_courtroom_question_sets(shared.read("GADG", id));
            } else if (const auto question_set = be16(topic, 2)) {
                sets.push_back(question_set);
            }
            if (!sets.empty()) item.topics.push_back({id, terminated_text(topic, 8), std::move(sets)});
        }
        if (!item.topics.empty()) witnesses.push_back(std::move(item));
    }
    return witnesses;
}

InterviewQuestion read_interview_question(Archive& shared, std::uint16_t id)
{
    const auto question = shared.read("QUES", id);
    const auto answer = shared.read("ANSW", be16(question, 20));
    if (answer.size() != 34) throw std::runtime_error("Invalid Mohawk answer record");
    return {id, terminated_text(question, 22), be16(question, 2), be16(answer, 0), be16(answer, 2)};
}

std::vector<InterviewQuestion> read_interview_questions(Archive& shared, std::uint16_t question_set)
{
    std::vector<InterviewQuestion> questions;
    if (!question_set) return questions;
    for (const auto id : read_id_list(shared.read("QSET", question_set))) {
        questions.push_back(read_interview_question(shared, id));
    }
    return questions;
}

std::vector<GadgetEntry> read_gadget_entries(Bytes bytes)
{
    const auto count = be16(bytes, 0);
    if (bytes.size() != 2 + static_cast<std::size_t>(count) * 4) throw std::runtime_error("Invalid Mohawk GADG entries");
    std::vector<GadgetEntry> entries;
    entries.reserve(count);
    for (std::size_t offset = 2; offset < bytes.size(); offset += 4) {
        entries.push_back({be16(bytes, offset), be16(bytes, offset + 2)});
    }
    return entries;
}

PcmWave read_pcm_wave(Bytes bytes)
{
    if (text(slice(bytes, 0, 4)) != "MHWK" || be32(bytes, 4) != bytes.size() - 8 ||
        text(slice(bytes, 8, 4)) != "WAVE") {
        throw std::runtime_error("Expected a Mohawk WAVE resource");
    }
    for (std::size_t offset = 12; offset < bytes.size();) {
        const auto tag = text(slice(bytes, offset, 4));
        const auto length = static_cast<std::size_t>(be32(bytes, offset + 4));
        const auto chunk = slice(bytes, offset + 8, length);
        if (tag == "Data") {
            constexpr std::size_t header_size = 20;
            const auto sample_rate = be16(chunk, 0);
            const auto sample_count = be32(chunk, 2);
            if (sample_rate == 0 || sample_count == 0 || be16(chunk, 6) != 0x0801 || be16(chunk, 8) != 0 ||
                length != header_size + static_cast<std::uint64_t>(sample_count)) {
                throw std::runtime_error("Expected uncompressed 8-bit mono Mohawk audio");
            }
            return {sample_rate, chunk.subspan(header_size, sample_count)};
        }
        offset += 8 + length + (length % 2);
    }
    throw std::runtime_error("The Mohawk WAVE has no data chunk");
}

std::vector<std::byte> read_midi(Bytes bytes)
{
    if (text(slice(bytes, 0, 4)) != "MHWK") throw std::runtime_error("Expected a Mohawk MIDI resource");
    const auto data = slice(bytes, 8, be32(bytes, 4));
    if (text(slice(data, 0, 4)) != "MIDI") throw std::runtime_error("Expected a Mohawk MIDI resource");

    std::vector<std::byte> midi;
    std::uint16_t expected_tracks = 0;
    unsigned tracks = 0;
    for (std::size_t offset = 4; offset < data.size();) {
        const auto tag = text(slice(data, offset, 4));
        const auto length = static_cast<std::size_t>(be32(data, offset + 4));
        const auto chunk = slice(data, offset + 8, length);
        if (tag == "MThd") {
            if (offset != 4 || chunk.size() != 6 || be16(chunk, 0) > 1 ||
                be16(chunk, 2) == 0 || be16(chunk, 4) == 0) {
                throw std::runtime_error("Invalid MIDI header");
            }
            expected_tracks = be16(chunk, 2);
            if (be16(chunk, 0) == 0 && expected_tracks != 1) throw std::runtime_error("Invalid MIDI track count");
        } else if (tag == "MTrk") {
            if (chunk.empty() || tracks >= expected_tracks) throw std::runtime_error("Invalid MIDI track");
            ++tracks;
        } else if (tag != "Prg#") {
            throw std::runtime_error("Unsupported Mohawk MIDI chunk");
        }
        if (tag != "Prg#") {
            const auto standard_chunk = data.subspan(offset, 8 + length);
            midi.insert(midi.end(), standard_chunk.begin(), standard_chunk.end());
        }
        offset += 8 + length;
    }
    if (tracks == 0 || tracks != expected_tracks) throw std::runtime_error("Missing MIDI tracks");
    return midi;
}

Bitmap decode_bitmap(Bytes bytes)
{
    const int width = be16(bytes, 0) & 0x3fff;
    const int height = be16(bytes, 2) & 0x3fff;
    const int stride = be16(bytes, 4) & 0x3ffe;
    if (be16(bytes, 6) != 0x0112) {
        throw std::runtime_error("Expected a tBMP with 8-bit indices, LZ packing and RLE scanlines");
    }
    if (width == 0 || height == 0 || stride < width) {
        throw std::runtime_error("Invalid Mohawk bitmap dimensions");
    }
    const auto size = be32(bytes, 8);
    const auto packed_size = be32(bytes, 12);
    const auto packed = slice(bytes, 18, packed_size);
    if (be16(bytes, 16) != 1024 || size > static_cast<std::size_t>(height) * (2 * stride + 3)) {
        throw std::runtime_error("Invalid Mohawk LZ header");
    }
    const auto data = unpack_bitmap(packed, size);
    Bitmap bitmap{width, height, {}};
    bitmap.pixels.reserve(static_cast<std::size_t>(width) * height);

    std::size_t position = 0;
    for (int y = 0; y < height; ++y) {
        const auto line_size = be16(data, position);
        const auto line = slice(data, position + 2, line_size);
        position += 2 + line_size;

        std::size_t encoded = 0;
        int remaining = width;
        while (remaining > 0) {
            const auto token = value(slice(line, encoded++, 1).front());
            const auto count = std::min(remaining, (token & 127) + 1);
            if ((token & 128) != 0) {
                bitmap.pixels.insert(bitmap.pixels.end(), count, value(slice(line, encoded++, 1).front()));
            } else {
                for (const auto pixel : slice(line, encoded, count)) {
                    bitmap.pixels.push_back(value(pixel));
                }
                encoded += count;
            }
            remaining -= count;
        }
    }
    return bitmap;
}

Palette read_palette(Bytes bytes)
{
    Palette palette{be16(bytes, 0), {}};
    const auto count = be16(bytes, 2);
    if (palette.first > 255 || count == 0 || palette.first + count > 256 ||
        bytes.size() != 4 + static_cast<std::size_t>(count) * 4) {
        throw std::runtime_error("Invalid Mohawk palette range");
    }
    palette.colors.reserve(count);
    for (std::size_t i = 4; i < bytes.size(); i += 4) {
        palette.colors.push_back({value(bytes[i]), value(bytes[i + 1]), value(bytes[i + 2])});
    }
    return palette;
}

void apply_palette(IndexedPalette& indexed, Bytes bytes)
{
    const auto update = read_palette(bytes);
    std::ranges::copy(update.colors, indexed.begin() + update.first);
}

} // namespace mohawk
