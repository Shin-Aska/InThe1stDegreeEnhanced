// SPDX-License-Identifier: GPL-3.0-only
#include "case_checkpoint.hpp"

#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;

void verify_save_replacement(const fs::path& directory)
{
    fs::create_directories(directory);
    const auto target = directory / "case.in1d";
    const auto old_stage = directory / "case.in1d.stage-0";
    const bool created_stage = fs::create_directory(old_stage);

    checkpoint::Case state;
    state.shared_digest = std::string(64, 'a');
    state.discs.push_back({1, std::string(64, 'b'), directory / fs::path(u8"donn\u00e9es disc 1.cue")});
    state.position = checkpoint::OfficePosition{checkpoint::OfficeShelf::documents, 0, 357, 200, 7};
    state.history.documents.insert(357);
    checkpoint::save(target, state);
    const auto office = checkpoint::load(target);
    if (office.discs.size() != 1 || office.discs.front().path != state.discs.front().path ||
        std::get<checkpoint::OfficePosition>(office.position).document_y != 200 || !office.history.documents.contains(357)) {
        throw std::runtime_error("The office checkpoint did not round-trip");
    }

    state.position = checkpoint::InterviewPosition{1, 2000, 2001, 0, 0};
    state.history.answers.push_back({1, 2000, 2001, 2004});
    checkpoint::save(target, state);
    const auto interview = checkpoint::load(target);
    if (std::get<checkpoint::InterviewPosition>(interview.position).followup != 0 ||
        interview.history.answers.size() != 1 || interview.history.answers.front().question != 2004 ||
        !fs::is_directory(old_stage)) {
        throw std::runtime_error("Replacing a checkpoint lost the completed topic or altered an older staging directory");
    }

    state.discs.push_back({2, std::string(64, 'c'), directory / "disc 2.iso"});
    state.trial_entered = true;
    state.position = checkpoint::InterviewPosition{2, 4500, 4502, std::nullopt, 2, true};
    checkpoint::save(target, state);
    const auto closing = checkpoint::load(target);
    if (closing.discs.size() != 2 || closing.discs.back().path != state.discs.back().path ||
        !closing.trial_entered || !std::get<checkpoint::InterviewPosition>(closing.position).closing) {
        throw std::runtime_error("The closing-arguments checkpoint did not round-trip");
    }

    for (const bool viewed : {false, true}) {
        state.position = checkpoint::VerdictPosition{5401, 5428, viewed};
        checkpoint::save(target, state);
        const auto verdict = std::get<checkpoint::VerdictPosition>(checkpoint::load(target).position);
        if (verdict.theft_asset != 5401 || verdict.homicide_asset != 5428 || verdict.viewed != viewed) {
            throw std::runtime_error("The two-count verdict checkpoint did not round-trip");
        }
    }
    if (created_stage) fs::remove(old_stage);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 2) throw std::runtime_error("Pass a directory for checkpoint test files");
        verify_save_replacement(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
