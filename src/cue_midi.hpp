// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cue_movie.hpp"

#include <fluidsynth.h>

#include <array>
#include <optional>
#include <string>

namespace cue {

// The case uses format-0 scores with channel events and timed loop markers.
// Keep event positions as audio frames so a loop can land inside a PCM block.
struct MidiScore {
    struct Event {
        std::uint64_t frame;
        std::uint8_t status, first, second;
    };
    std::vector<Event> events;
    std::uint64_t end = 0;
    std::optional<std::uint64_t> loop;
    std::size_t repeat_from = 0;
};

[[nodiscard]] MidiScore read_case_music(std::span<const std::byte> midi);

class MidiTrack {
public:
    explicit MidiTrack(std::span<const std::byte> midi, bool interactive = false, std::string bank = {});
    MidiTrack(const MidiTrack&) = delete;
    MidiTrack& operator=(const MidiTrack&) = delete;

    // Replace the current sequence without reloading the instrument bank.
    void start(std::span<const std::byte> midi, bool interactive = false);
    void fade(std::span<const std::byte> automation);
    [[nodiscard]] bool fading() const { return fade_.has_value(); }

    // Advances the MIDI sample clock and returns interleaved stereo PCM.
    [[nodiscard]] std::span<const float> render();

private:
    struct Cursor {
        MidiScore score;
        std::size_t next = 0;
        std::uint64_t frame = 0;
    };
    std::optional<Cursor> music_, fade_;
    std::uint64_t dispatch(Cursor& cursor);
    static constexpr int block_frames = 1024;
    std::unique_ptr<fluid_settings_t, decltype(&delete_fluid_settings)> settings_{nullptr, delete_fluid_settings};
    std::unique_ptr<fluid_synth_t, decltype(&delete_fluid_synth)> synth_{nullptr, delete_fluid_synth};
    std::unique_ptr<fluid_player_t, decltype(&delete_fluid_player)> player_{nullptr, delete_fluid_player};
    std::array<float, block_frames * audio_channels> samples_{};
};

} // namespace cue
