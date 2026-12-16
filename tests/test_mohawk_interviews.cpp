// SPDX-License-Identifier: GPL-3.0-only
#include "mohawk.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {

void verify_interviews(const std::filesystem::path& cue)
{
    disc::Image image(cue);
    const bool courtroom = image.volume_label() == "1STDEGREE2";
    const std::string disc = courtroom ? "2" : "1";
    const auto resources = "RSRC" + disc + '/';
    const auto location = courtroom ? mohawk::InterviewLocation::courtroom : mohawk::InterviewLocation::office;
    mohawk::Archive shared(image.open_file(resources + "SHARED.MHK"));
    mohawk::Archive assets(image.open_file(resources + "ASSETLI" + disc + ".MHK"));
    mohawk::Archive audio(image.open_file(resources + "AUDIO" + disc + ".MHK"));
    mohawk::Archive graphics(image.open_file(resources + "AL236_" + disc + ".MHK"));
    const auto witnesses = mohawk::read_interview_witnesses(shared, location);
    std::vector<std::uint16_t> pending;
    for (const auto& witness : witnesses) {
        for (const auto& topic : witness.topics) pending.insert(pending.end(), topic.question_sets.begin(), topic.question_sets.end());
    }
    if (witnesses.size() != (courtroom ? 6u : 3u) || pending.size() != (courtroom ? 28u : 9u)) {
        throw std::runtime_error("Missing witness interview entries");
    }

    if (courtroom) {
        const auto clips = mohawk::read_movie_sequence(assets.read("ASET", 4504));
        if (clips.size() != 3 || clips[0].movie != "HQHAND/HA0004A.MOV" || clips[1].movie != "HQHAND/HA0004B.MOV" ||
            clips[2].movie != "HQHAND/HA0004C.MOV" || clips[1].background.bitmap != 5508 || clips[1].x != 160 || clips[1].y != 28) {
            throw std::runtime_error("The three-clip courtroom response lost its order or backdrop placement");
        }
    } else {
        const auto first = mohawk::read_interview_questions(shared, 2001);
        if (first.size() != 2 || first[0].id != 2003 || first[0].prompt != 1002 || first[0].followup != 2002) {
            throw std::runtime_error("The first topic lost its question order or follow-up link");
        }
    }
    std::set<std::uint16_t> visited_sets;
    std::set<std::uint16_t> visited_questions;
    std::set<std::uint16_t> visited_assets;
    std::size_t clip_count = 0;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (!visited_sets.insert(id).second) continue;
        for (const auto& question : mohawk::read_interview_questions(shared, id)) {
            if (!visited_questions.insert(question.id).second) continue;
            const auto wave_data = audio.read("tWAV", question.prompt);
            const auto wave = mohawk::read_pcm_wave(wave_data);
            if (wave.sample_rate != 11025 || std::ranges::all_of(wave.samples, [](std::byte sample) {
                return sample == std::byte{0x80};
            })) {
                throw std::runtime_error("Missing PCM at tWAV:" + std::to_string(question.prompt));
            }
            if (visited_assets.insert(question.answer_asset).second) {
                for (const auto& movie : mohawk::read_movie_sequence(assets.read("ASET", question.answer_asset))) {
                    if (image.open_file("MOVIES" + disc + '/' + movie.movie).size() == 0) {
                        throw std::runtime_error("Empty response movie: " + movie.movie);
                    }
                    if (courtroom) {
                        if (graphics.read("tBMP", movie.background.bitmap).empty() || graphics.read("tPAL", movie.background.palette).empty()) {
                            throw std::runtime_error("Empty courtroom backdrop for " + movie.movie);
                        }
                    }
                    ++clip_count;
                }
            }
            if (question.followup) pending.push_back(question.followup);
        }
    }
    if (visited_sets.size() != (courtroom ? 77u : 52u) || visited_questions.size() != (courtroom ? 121u : 102u) ||
        (courtroom && clip_count != 79)) {
        throw std::runtime_error("The interview graph lost reachable questions or response clips");
    }
    std::cout << "Verified " << visited_questions.size() << " prompts and " << clip_count << " response clips across "
              << visited_sets.size() << " question sets\n";
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 2) throw std::runtime_error("Pass the path to the original disc (.cue or .iso)");
        verify_interviews(std::filesystem::path(argv[1]));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
