// SPDX-License-Identifier: GPL-3.0-only
#include "cue_midi.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cue {
namespace {

std::string sound_bank(fluid_settings_t* settings)
{
    if (const char* custom = SDL_getenv("IN1D_SOUNDFONT"); custom && *custom) return custom;
    if (const auto* base = SDL_GetBasePath()) {
        const std::filesystem::path root(std::u8string(base, base + SDL_strlen(base)));
        for (const auto& folder : {root, root.parent_path().parent_path() / "share" / "inthe1stdegreeenhanced"}) {
            const auto bank = folder / "soundfonts" / "GeneralUser-GS.sf2";
            if (std::filesystem::is_regular_file(bank)) {
                const auto encoded = bank.u8string();
                return {encoded.begin(), encoded.end()};
            }
        }
    }
#ifdef _WIN32
    wchar_t directory[MAX_PATH];
    const auto length = GetSystemDirectoryW(directory, MAX_PATH);
    if (length != 0 && length < MAX_PATH) {
        const auto path = std::filesystem::path(directory) / L"drivers" / L"gm.dls";
        if (std::filesystem::is_regular_file(path)) {
            const auto encoded = path.u8string();
            return {encoded.begin(), encoded.end()};
        }
    }
#endif
    char* path = nullptr;
    if (fluid_settings_getstr_default(settings, "synth.default-soundfont", &path) == FLUID_OK && path && *path) return path;
    throw std::runtime_error("No General MIDI instrument bank was found");
}

} // namespace

MidiScore read_case_music(std::span<const std::byte> midi)
{
    const auto invalid = [] { return std::runtime_error("Invalid case MIDI event stream"); };
    const auto take = [&](std::size_t n) {
        if (n > midi.size()) throw invalid();
        const auto data = midi.first(n);
        midi = midi.subspan(n);
        return data;
    };
    const auto integer = [&](int n) {
        std::uint32_t value = 0;
        for (auto b : take(n)) value = (value << 8) | std::to_integer<unsigned>(b);
        return value;
    };
    const auto variable = [&] {
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const auto b = integer(1);
            value = (value << 7) | (b & 127);
            if (b < 128) return value;
        }
        throw invalid();
    };
    if (integer(4) != 0x4d546864 || integer(4) != 6 || integer(2) != 0 || integer(2) != 1) throw invalid();
    const auto division = integer(2);
    if (!division || division >= 0x8000 || integer(4) != 0x4d54726b) throw invalid();
    const auto length = integer(4);
    if (length != midi.size()) throw invalid();
    MidiScore score;
    double frame = 0;
    unsigned tempo = 500000, status = 0;
    while (!midi.empty()) {
        const auto delta = variable();
        // 1:1f57 finishes the entire tick before 1:14ef performs the seek.
        // Track 1302 has five audible notes *after* its loop-end marker.
        if (score.end && delta) return score;
        frame += double(delta) * tempo * audio_rate / (division * 1000000.0);
        const auto now = static_cast<std::uint64_t>(std::llround(frame));
        if (midi.empty()) throw invalid();
        if (std::to_integer<unsigned>(midi.front()) >= 128) status = integer(1);
        if (status == 0xff) {
            const auto type = integer(1);
            const auto size = variable();
            if (type == 0x51 && size == 3) {
                tempo = integer(3);
                if (!tempo) throw invalid();
                continue;
            }
            const auto data = take(size);
            if (type == 0x2f && size == 0) {
                if (!score.end) {
                    score.end = now;
                    score.loop.reset();
                    score.repeat_from = 0;
                }
                return score;
            }
            if (type != 6) continue;
            const std::string_view marker(reinterpret_cast<const char*>(data.data()), data.size());
            // 1:1c2a replaces the saved time on every start marker. 1109
            // seeks to its current time (1:175d), then ends one tick later.
            if (marker == "loop start") {
                score.loop = now;
                score.repeat_from = score.events.size();
            } else if (marker == "loop end" && score.loop && now > *score.loop) {
                score.end = now;
            }
            continue;
        }
        const auto kind = status >> 4;
        if (kind != 8 && kind != 9 && kind != 11 && kind != 12) throw invalid();
        const auto first = integer(1);
        const auto second = kind == 12 ? 0u : integer(1);
        if (first >= 128 || second >= 128) throw invalid();
        score.events.push_back({now, std::uint8_t(status), std::uint8_t(first), std::uint8_t(second)});
        // The silent seek (1:172d, 1880, 1f3f) consumes the target tick.
        if (score.loop && now == *score.loop) score.repeat_from = score.events.size();
    }
    throw invalid();
}

MidiTrack::MidiTrack(std::span<const std::byte> midi, bool interactive, std::string bank)
{
    settings_.reset(new_fluid_settings());
    if (!settings_ || fluid_settings_setnum(settings_.get(), "synth.sample-rate", audio_rate) != FLUID_OK ||
        fluid_settings_setstr(settings_.get(), "player.timing-source", "sample") != FLUID_OK) {
        throw std::runtime_error("Could not configure the MIDI synthesizer");
    }
    if (bank.empty()) bank = sound_bank(settings_.get());
    if (bank.ends_with("GeneralUser-GS.sf2")) {
        // GeneralUser GS 2.0.3 documentation, section 3.0.2. Make the mix
        // consistent on FluidSynth 2.3 and 2.4, whose defaults differ.
        fluid_settings_setnum(settings_.get(), "synth.reverb.damp", 0.3);
        fluid_settings_setnum(settings_.get(), "synth.reverb.level", 0.7);
        fluid_settings_setnum(settings_.get(), "synth.reverb.room-size", 0.5);
        fluid_settings_setnum(settings_.get(), "synth.reverb.width", 0.8);
        fluid_settings_setnum(settings_.get(), "synth.chorus.depth", 3.6);
        fluid_settings_setnum(settings_.get(), "synth.chorus.level", 0.55);
        fluid_settings_setint(settings_.get(), "synth.chorus.nr", 4);
        fluid_settings_setnum(settings_.get(), "synth.chorus.speed", 0.36);
    }
    synth_.reset(new_fluid_synth(settings_.get()));
    if (!synth_) throw std::runtime_error("Could not initialize the MIDI synthesizer");
    fluid_synth_set_interp_method(synth_.get(), -1, FLUID_INTERP_7THORDER);
    if (fluid_synth_sfload(synth_.get(), bank.c_str(), true) < 0) {
        throw std::runtime_error("Could not load the General MIDI instrument bank: " + bank);
    }
    std::clog << "MIDI instrument bank | " << bank << '\n';
    start(midi, interactive);
}

void MidiTrack::start(std::span<const std::byte> midi, bool interactive)
{
    if (player_ || music_) {
        player_.reset();
        music_.reset();
        fade_.reset();
        fluid_synth_all_sounds_off(synth_.get(), -1);
        fluid_synth_system_reset(synth_.get());
    }
    if (interactive) {
        music_ = Cursor{read_case_music(midi)};
        return;
    }
    player_.reset(new_fluid_player(synth_.get()));
    if (!player_ || fluid_player_add_mem(player_.get(), midi.data(), midi.size()) != FLUID_OK ||
        fluid_player_play(player_.get()) != FLUID_OK) {
        throw std::runtime_error("Could not start the MIDI track");
    }
}

void MidiTrack::fade(std::span<const std::byte> automation)
{
    if (music_ && !fade_) fade_ = Cursor{read_case_music(automation)};
}

std::uint64_t MidiTrack::dispatch(Cursor& cursor)
{
    const auto& score = cursor.score;
    while (cursor.next < score.events.size()) {
        const auto& e = score.events[cursor.next];
        if (e.frame > cursor.frame) return e.frame - cursor.frame;
        const int channel = e.status & 15;
        switch (e.status >> 4) {
        case 8: fluid_synth_noteoff(synth_.get(), channel, e.first); break;
        case 9: fluid_synth_noteon(synth_.get(), channel, e.first, e.second); break;
        case 11: fluid_synth_cc(synth_.get(), channel, e.first, e.second); break;
        case 12: fluid_synth_program_change(synth_.get(), channel, e.first); break;
        }
        ++cursor.next;
    }
    return score.end - cursor.frame;
}

std::span<const float> MidiTrack::render()
{
    if (music_) {
        auto& c = *music_;
        int written = 0;
        while (written < block_frames) {
            if (c.frame == c.score.end && c.score.loop) {
                dispatch(c);
                c.frame = *c.score.loop;
                c.next = c.score.repeat_from;
            }
            const auto until_event = dispatch(c);
            auto count = std::uint64_t(block_frames - written);
            // Fade 1303 is a separate controller track. It still runs to
            // completion if the outgoing one-shot runs out of notes first.
            if (until_event || !fade_) count = std::min(count, until_event);
            if (fade_) count = std::min(count, dispatch(*fade_));
            if (!count) break;
            auto* out = samples_.data() + written * audio_channels;
            if (fluid_synth_write_float(synth_.get(), int(count), out, 0, audio_channels,
                                        out, 1, audio_channels) != FLUID_OK)
                throw std::runtime_error("Could not synthesize case music");
            if (until_event) c.frame += count;
            if (fade_) fade_->frame += count;
            written += int(count);
        }
        return std::span{samples_}.first(written * audio_channels);
    }
    if (fluid_player_get_status(player_.get()) == FLUID_PLAYER_DONE) return {};
    if (fluid_synth_write_float(synth_.get(), block_frames, samples_.data(), 0, audio_channels,
        samples_.data(), 1, audio_channels) != FLUID_OK) {
        throw std::runtime_error("Could not synthesize MIDI audio");
    }
    return samples_;
}

} // namespace cue
