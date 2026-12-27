// SPDX-License-Identifier: GPL-3.0-only
#include "cue_movie.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

// Independently counted from mvhd, stts and elst in the two English discs.
// Times are in 1/600 s. The audio column includes empty edits.
struct Sample {
    std::string_view path;
    int movie, audio, frames, second, last;
    int silence = 0, length = 0;
};
constexpr Sample cases[] = {
    {"MOVIES1/RQZACK/RA0062.MOV",     3000,  3000,  75, 40,  2960, 0, 80},
    {"MOVIES2/RQARTTH/RT00021.MOV",  22440, 22440, 561, 40, 22400, 0, 40},
    {"MOVIES1/CLOSNEWS/410B.MOV",    17440, 17440, 423, 40, 16880},
    {"MOVIES1/CLOSNEWS/412.MOV",     14540, 14539, 364, 40, 14500, 4160, 20},
    {"MOVIES1/CLOSNEWS/413.MOV",     26224, 26223, 657,  4, 26184},
    {"MOVIES1/CLOSNEWS/415.MOV",     21448, 21448, 537,  8, 21408, 6127, 1},
    {"MOVIES1/NIS/142.MOV",          32640, 32145, 816, 40, 32600},
    {"MOVIES1/SIMTAPES/STP_1.MOV",   23310, 23310, 467, 40, 23250},
    {"MOVIES1/VERDICTS/FV_0.MOV",     6620,  6619, 166, 40,  6600},
    {"MOVIES1/YQGUN/YA0021.MOV",     11740, 11659, 294, 40, 11700},
    {"MOVIES2/HQBRUISE/HA0001.MOV",   9960,  9960, 249, 40,  9920},
    {"MOVIES2/HQBRUISE/HT00010.MOV", 16820, 16502, 421, 40, 16800},
    {"MOVIES2/RQARTTH/RT00022A.MOV", 22110, 22110, 553, 40, 22070},
    {"MOVIES2/SIMONEWS/534.MOV",     36280, 36240, 907, 40, 36240, 16919, 1},
    {"MOVIES2/YQGUN/YT00011.MOV",    25800, 25800, 645, 40, 25760},
};

void check(disc::Image& disc, const std::string& path, bool log)
{
    cue::Movie movie(disc.open_file(path));
    const bool buffered = path == "MOVIES1/NIS/142.MOV";
    if (buffered) movie.preload();
    const auto loaded = movie.bytes_read();
    std::vector<float> audio;
    std::deque<cue::VideoFrame> queue;
    std::vector<int> ticks;
    do {
        const bool more = movie.advance(queue, audio);
        for (const auto& frame : queue) {
            // All English movie apertures are opaque. A valid timeline
            // alone won't detect a transparent movie over its backdrop.
            for (std::size_t p = 3; p < frame.rgba.size(); p += 4)
                if (frame.rgba[p] != 255)
                    throw std::runtime_error(path + " transparent movie frame " + std::to_string(ticks.size()));
            const auto tick = static_cast<int>(std::lround(frame.seconds * 600));
            if ((ticks.empty() ? tick != 0 : tick <= ticks.back()) || frame.seconds >= movie.duration())
                throw std::runtime_error(path + " frame outside the presentation timeline");
            ticks.push_back(tick);
        }
        queue.clear();
        if (!more) break;
    } while (true);
    if (buffered && movie.bytes_read() != loaded)
        throw std::runtime_error(path + " read the disc during buffered playback");
    const int duration = static_cast<int>(std::lround(movie.duration() * 600));
    constexpr int samples = cue::audio_channels * (cue::audio_rate / 600);
    if (ticks.empty() || audio.empty() || audio.size() % samples)
        throw std::runtime_error(path + " incomplete movie or misaligned audio");
    for (const auto& s : cases) {
        if (s.path != path) continue;
        if (duration != s.movie || audio.size() != std::size_t(s.audio) * samples ||
            ticks.size() != std::size_t(s.frames) || ticks[1] != s.second || ticks.back() != s.last)
            throw std::runtime_error(path + " incorrect picture or sound edit");
        const auto first = audio.begin() + s.silence * samples;
        if (!std::all_of(first, first + s.length * samples, [](float v) { return v == 0; }) ||
            std::ranges::none_of(audio, [](float v) { return std::abs(v) > 0.01f; }))
            throw std::runtime_error(path + " incorrect silence or muted sound");
    }
    if (log) {
        std::cout << path << ' ' << duration << ' ' << audio.size() / samples;
        for (auto tick : ticks) std::cout << ' ' << tick;
        std::cout << '\n';
    }
}

int scan(disc::Image& disc, const std::string& directory)
{
    int count = 0;
    for (const auto& entry : disc.list(directory)) {
        const auto path = directory + "/" + entry.name;
        if (entry.is_directory) count += scan(disc, path);
        else if (path.ends_with(".MOV")) {
            check(disc, path, true);
            ++count;
        }
    }
    return count;
}

} // namespace

int main(int argc, char** argv) try
{
    if (argc < 3) throw std::runtime_error("Expected both game disc paths");
    disc::Image one(argv[1]), two(argv[2]);
    if (argc > 3 && std::string_view(argv[3]) == "--all") {
        if (scan(one, "MOVIES1") != 198 || scan(two, "MOVIES2") != 216)
            throw std::runtime_error("Incomplete disc scan");
    } else {
        for (const auto& s : cases) check(s.path[6] == '1' ? one : two, std::string(s.path), false);
    }
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
