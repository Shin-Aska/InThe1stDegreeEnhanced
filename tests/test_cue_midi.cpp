// SPDX-License-Identifier: GPL-3.0-only
#include "cue_midi.hpp"
#include "mohawk.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void verify_case_scores(const std::filesystem::path& first, const std::filesystem::path& second)
{
    disc::Image one(first), two(second);
    mohawk::Archive common(one.open_file("MIDI3WIN.MHK")), office(one.open_file("RSRC1/MIDI1WIN.MHK")),
        court(two.open_file("RSRC2/MIDI2WIN.MHK"));
    int count = 0, loops = 0;
    constexpr std::size_t fade_frames = cue::audio_rate * 24 / 10; // 1920 ticks at 480 PPQ, 600000 us per beat
    for (auto* source : {&office, &court, &common}) {
        for (const auto& item : source->resources()) {
            if (item.type != "tMID") continue;
            const auto score = cue::read_case_music(mohawk::read_midi(source->read("tMID", item.id)));
            if (score.events.empty() || !score.end) throw std::runtime_error("Missing MIDI events");
            ++count;
            const bool once = item.id == 1100 || item.id == 1109 || item.id == 1202 || item.id == 1203 || item.id == 1303;
            if (once == score.loop.has_value()) throw std::runtime_error("Wrong MIDI repeat mode");
            if (score.loop) {
                ++loops;
                if (*score.loop >= score.end || score.repeat_from >= score.events.size())
                    throw std::runtime_error("Empty MIDI repeat region");
                if (score.events[score.repeat_from].frame <= *score.loop ||
                    (score.repeat_from && score.events[score.repeat_from-1].frame > *score.loop))
                    throw std::runtime_error("Seek did not consume the loop-start tick");
            }
            if (item.id == 1109 && (score.end != 7927738 || score.repeat_from))
                throw std::runtime_error("Duplicate loop start did not reach the end of Ruby's theme");
            if (item.id == 1302 && (score.repeat_from != 318 || score.events.size() != 422 ||
                score.events[417].frame != score.end || score.events[416].frame >= score.end ||
                score.events[417].second != 100 || score.events.back().second != 100))
                throw std::runtime_error("Dropped notes at the loop boundary");
            if (item.id == 1303 && (score.events.size() != 512 || score.end != fade_frames))
                throw std::runtime_error("Wrong fade envelope");
        }
    }
    if (count != 33 || loops != 28) throw std::runtime_error("Missing case music");
    const auto music = mohawk::read_midi(court.read("tMID", 1201));
    const auto score = cue::read_case_music(music);
    cue::MidiTrack track(music, true);
    std::size_t frames = 0;
    bool audible = false;
    while (frames < score.end + 3*cue::audio_rate) {
        const auto block = track.render();
        if (block.empty()) throw std::runtime_error("The courtroom theme stopped at its loop marker");
        if (frames >= score.end) for (float sample : block) audible |= std::abs(sample) > 0.001f;
        frames += block.size()/cue::audio_channels;
    }
    if (!audible) throw std::runtime_error("Silent loop");
    track.fade(mohawk::read_midi(common.read("tMID", 1303)));
    frames = 0;
    while (frames <= fade_frames) {
        const auto block = track.render();
        if (block.empty()) break;
        frames += block.size()/cue::audio_channels;
    }
    if (frames != fade_frames) throw std::runtime_error("Incorrect MIDI fade duration");
    track.start(mohawk::read_midi(office.read("tMID", 1100)), true);
    frames = 0;
    while (frames < 30*cue::audio_rate) {
        const auto block = track.render();
        if (block.empty()) break;
        frames += block.size()/cue::audio_channels;
    }
    if (frames < 10*cue::audio_rate || frames >= 30*cue::audio_rate || track.fading())
        throw std::runtime_error("Opening music did not play once");
    track.start(mohawk::read_midi(office.read("tMID", 1100)), true);
    for (int i = 0; i < 500; ++i) (void)track.render();
    track.fade(mohawk::read_midi(common.read("tMID", 1303)));
    frames = 0;
    while (frames <= fade_frames) {
        const auto block = track.render();
        if (block.empty()) break;
        frames += block.size()/cue::audio_channels;
    }
    if (frames != fade_frames) throw std::runtime_error("One-shot cut the MIDI fade short");
    std::cout << "Verified 33 case scores, 28 loops and the 2.4-second fade\n";
}

void verify_midi(const std::filesystem::path& cue_path, std::string_view archive_path, std::uint16_t id)
{
    disc::Image image(cue_path);
    mohawk::Archive archive(image.open_file(archive_path));
    const auto midi = mohawk::read_midi(archive.read("tMID", id));
    if (midi.size() < 22 || std::string_view(reinterpret_cast<const char*>(midi.data()), 4) != "MThd" ||
        std::string_view(reinterpret_cast<const char*>(midi.data() + 14), 4) != "MTrk") {
        throw std::runtime_error("The resource did not yield a Standard MIDI File");
    }

    cue::MidiTrack track(midi);
    for (int i = 0; i < 10; ++i) (void)track.render();
    track.start(midi);
    constexpr std::size_t limit = 180 * cue::audio_rate * cue::audio_channels;
    std::size_t samples = 0;
    std::size_t audible = 0;
    while (samples < limit) {
        const auto block = track.render();
        if (block.empty()) break;
        for (const float sample : block) {
            if (!std::isfinite(sample)) throw std::runtime_error("The synthesizer emitted invalid audio");
            if (std::abs(sample) > 0.001f) ++audible;
        }
        samples += block.size();
    }
    if (samples >= limit || audible < cue::audio_rate) throw std::runtime_error("The MIDI track did not render and finish");
    std::cout << image.volume_label() << " tMID:" << id << " | "
              << static_cast<double>(samples) / (cue::audio_rate * cue::audio_channels)
              << " seconds rendered | " << audible << " audible samples\n";
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 3) throw std::runtime_error("Pass Disc 1 and Disc 2 (.cue or .iso)");
        verify_midi(argv[1], "MIDI3WIN.MHK", 1304);
        verify_midi(argv[1], "RSRC1/MIDI1WIN.MHK", 1103);
        verify_midi(argv[2], "RSRC2/MIDI2WIN.MHK", 1202);
        verify_case_scores(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
