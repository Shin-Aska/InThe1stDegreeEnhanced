// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "disc_image.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mohawk {

struct Resource {
    std::string type;
    std::uint16_t id;
    std::uint32_t offset;
    std::uint32_t size;
    std::string name;
};

class Archive {
public:
    explicit Archive(disc::File file);

    [[nodiscard]] const std::vector<Resource>& resources() const { return resources_; }
    [[nodiscard]] std::vector<std::byte> read(std::string_view type, std::uint16_t id);

private:
    disc::File file_;
    std::vector<Resource> resources_;
};

struct StillAsset {
    std::uint16_t bitmap;
    std::uint16_t palette;
};

struct MovieAsset {
    StillAsset background;
    std::string movie;
    std::uint16_t x;
    std::uint16_t y;
    bool full_canvas;
    std::uint16_t poster = 0;
};

struct PositionedStill {
    StillAsset artwork;
    std::uint16_t x;
    std::uint16_t y;
    bool overlay;
    int shift = 0;
};

enum class SceneWait { media, movie, narration, timer };

struct SceneStep {
    std::vector<PositionedStill> layers;
    std::optional<MovieAsset> movie;
    std::optional<std::uint16_t> narration;
    std::optional<std::uint16_t> midi;
    SceneWait wait = SceneWait::media;
    std::uint32_t milliseconds = 0;
    std::uint16_t music_variant = 0;
    bool suspend_music = false;
};

struct OfficeClip {
    std::string title;
    std::string path;
    // Several movies may belong to the same CLIP entry in a TAPE.
    std::uint16_t tape_asset = 0;
};

struct OfficeCollection {
    std::uint16_t id;
    std::string title;
    std::vector<OfficeClip> clips;
};

struct OfficeDocument {
    std::string title;
    StillAsset artwork;
};

struct OfficeCatalog {
    StillAsset artwork;
    std::vector<OfficeCollection> witnesses;
    std::vector<OfficeCollection> tapes;
    std::vector<OfficeDocument> documents;
};

enum class InterviewLocation { office, courtroom };

struct InterviewTopic {
    std::uint16_t id;
    std::string title;
    std::vector<std::uint16_t> question_sets;
};

struct InterviewWitness {
    std::uint16_t id;
    std::string name;
    std::vector<InterviewTopic> topics;
};

struct InterviewQuestion {
    std::uint16_t id;
    std::string text;
    std::uint16_t prompt;
    std::uint16_t answer_asset;
    std::uint16_t followup;
};

struct GadgetEntry {
    std::uint16_t condition;
    std::uint16_t target;
};

struct PcmWave {
    int sample_rate;
    std::span<const std::byte> samples;
};

struct Bitmap {
    int width;
    int height;
    std::vector<std::uint8_t> pixels;
};

struct Palette {
    std::uint16_t first;
    std::vector<std::array<std::uint8_t, 3>> colors;
};

using IndexedPalette = std::array<std::optional<std::array<std::uint8_t, 3>>, 256>;

[[nodiscard]] StillAsset read_still_asset(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<MovieAsset> read_tape_assets(std::span<const std::byte> bytes);
[[nodiscard]] OfficeCatalog read_office_catalog(Archive& assets, Archive& shared, std::span<const std::string> movies);
[[nodiscard]] std::vector<InterviewWitness> read_interview_witnesses(Archive& shared, InterviewLocation location);
[[nodiscard]] InterviewQuestion read_interview_question(Archive& shared, std::uint16_t id);
[[nodiscard]] std::vector<InterviewQuestion> read_interview_questions(Archive& shared, std::uint16_t question_set);
[[nodiscard]] std::vector<GadgetEntry> read_gadget_entries(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<MovieAsset> read_movie_sequence(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<SceneStep> read_scene_sequence(std::span<const std::byte> bytes);
// The decoded PCM view is valid for the lifetime of the supplied resource bytes.
[[nodiscard]] PcmWave read_pcm_wave(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<std::byte> read_midi(std::span<const std::byte> bytes);
[[nodiscard]] Bitmap decode_bitmap(std::span<const std::byte> bytes);
[[nodiscard]] Palette read_palette(std::span<const std::byte> bytes);
void apply_palette(IndexedPalette& indexed, std::span<const std::byte> bytes);

} // namespace mohawk
