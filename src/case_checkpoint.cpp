// SPDX-License-Identifier: GPL-3.0-only
#include "case_checkpoint.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace checkpoint {
namespace {

namespace fs = std::filesystem;
constexpr std::string_view format = "IN1D-CASE";
constexpr unsigned version = 4;

[[noreturn]] void invalid()
{
    throw std::runtime_error("Invalid or incomplete case save");
}

std::string word(std::istream& input)
{
    std::string value;
    if (!(input >> value)) invalid();
    return value;
}

void expect(std::istream& input, std::string_view expected)
{
    if (word(input) != expected) invalid();
}

template<class T>
T unsigned_value(std::string_view value)
{
    T result{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end) invalid();
    return result;
}

std::uint16_t id(std::istream& input)
{
    return unsigned_value<std::uint16_t>(word(input));
}

bool flag(std::istream& input)
{
    const auto value = id(input);
    if (value > 1) invalid();
    return value == 1;
}

std::size_t count(std::istream& input, std::uintmax_t file_size)
{
    const auto size = unsigned_value<std::size_t>(word(input));
    if (size > file_size) invalid();
    return size;
}

std::string digest(std::istream& input)
{
    auto value = word(input);
    if (value.size() != 64 || !std::ranges::all_of(value, [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    })) invalid();
    return value;
}

std::string quoted_text(std::istream& input)
{
    input >> std::ws;
    std::string value;
    if (input.peek() != '"' || !(input >> std::quoted(value)) || value.empty() || value.find('\0') != std::string::npos) invalid();
    return value;
}

bool game_disc(std::uint16_t number)
{
    return number == 1 || number == 2;
}

struct SaveStage {
    explicit SaveStage(const fs::path& target)
    {
        for (unsigned suffix = 0;; ++suffix) {
            directory = target;
            directory += ".stage-" + std::to_string(suffix);
            std::error_code error;
            if (fs::create_directory(directory, error)) break;
            if (error && error != std::errc::file_exists) throw fs::filesystem_error("Could not stage the case save", directory, error);
        }
    }

    ~SaveStage()
    {
        std::error_code ignored;
        fs::remove(directory / "save", ignored);
        fs::remove(directory, ignored);
    }

    fs::path directory;
};

} // namespace

Case load(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Could not open the case save");
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    if (length < 0) invalid();
    const auto file_size = static_cast<std::uintmax_t>(length);
    input.seekg(0);
    expect(input, format);
    const auto saved_version = id(input);
    if (saved_version < 1 || saved_version > version) throw std::runtime_error("Unsupported case save version");

    Case state;
    expect(input, "shared");
    state.shared_digest = digest(input);
    expect(input, "discs");
    const auto volumes = id(input);
    if (!game_disc(volumes)) invalid();
    for (unsigned i = 0; i < volumes; ++i) {
        const auto number = id(input);
        if (!game_disc(number) || std::ranges::any_of(state.discs, [number](const auto& disc) { return disc.number == number; })) invalid();
        auto hash = digest(input);
        const auto cue = quoted_text(input);
        state.discs.push_back({number, std::move(hash), fs::path(std::u8string(cue.begin(), cue.end()))});
    }

    const auto view = word(input);
    if (view == "office") {
        const auto shelf = id(input);
        if (shelf > static_cast<unsigned>(OfficeShelf::documents)) invalid();
        state.position = OfficePosition{static_cast<OfficeShelf>(shelf), id(input), id(input), id(input), id(input)};
    } else if (view == "interview" || (saved_version >= 2 && view == "closing")) {
        InterviewPosition position{id(input), id(input), id(input)};
        if (!game_disc(position.disc) || (position.topic && !position.witness)) invalid();
        position.closing = view == "closing";
        if (position.closing && position.disc != 2) invalid();
        const auto set = word(input);
        if (set != "start") {
            if (!position.topic) invalid();
            position.followup = unsigned_value<std::uint16_t>(set);
        }
        position.row = id(input);
        state.position = position;
    } else if (saved_version >= 2 && view == "verdict") {
        const VerdictPosition position{id(input), id(input), flag(input)};
        if (!position.theft_asset || !position.homicide_asset) invalid();
        state.position = position;
    } else {
        invalid();
    }

    expect(input, "documents");
    for (auto left = count(input, file_size); left; --left) {
        const auto document = id(input);
        if (!document || !state.history.documents.insert(document).second) invalid();
    }
    expect(input, "recordings");
    for (auto left = count(input, file_size); left; --left) {
        if (!state.history.recordings.insert(quoted_text(input)).second) invalid();
    }
    expect(input, "answers");
    for (auto left = count(input, file_size); left; --left) {
        const Answer answer{id(input), id(input), id(input), id(input)};
        if (!game_disc(answer.disc) || !answer.witness || !answer.topic || !answer.question) invalid();
        state.history.answers.push_back(answer);
    }
    const auto* interview = std::get_if<InterviewPosition>(&state.position);
    const bool in_court = (interview && interview->disc == 2) || std::holds_alternative<VerdictPosition>(state.position) ||
        std::ranges::any_of(state.history.answers, [](const Answer& answer) { return answer.disc == 2; });
    if (saved_version >= 2) {
        expect(input, "trial");
        state.trial_entered = flag(input);
        if (in_court && !state.trial_entered) invalid();
    } else {
        state.trial_entered = in_court;
    }
    if (saved_version >= 3) {
        if (!std::holds_alternative<OfficePosition>(state.position) || !state.history.answers.empty()) invalid();
        expect(input, "play");
        DiscPlay play;
        play.legacy = saved_version == 3;
        play.topic = id(input);
        play.list_witnesses = flag(input);
        const auto size = count(input, file_size);
        if (size > 4096) invalid();
        for (std::size_t i = 0; i < size; ++i) play.commands.push_back(id(input));
        state.play = std::move(play);
    }
    input >> std::ws;
    if (input.bad() || input.peek() != std::char_traits<char>::eof()) invalid();
    return state;
}

void save(const fs::path& path, const Case& state)
{
    const auto target = fs::absolute(path);
    fs::create_directories(target.parent_path());
    const SaveStage stage(target);
    const auto temporary = stage.directory / "save";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) throw std::runtime_error("Could not create the case save");
    output << format << ' ' << (state.play ? (state.play->legacy ? 3 : version) : 2)
           << "\nshared " << state.shared_digest << "\ndiscs " << state.discs.size() << '\n';
    for (const auto& disc : state.discs) {
        const auto cue = disc.cue.u8string();
        output << disc.number << ' ' << disc.asset_digest << ' ' << std::quoted(std::string(cue.begin(), cue.end())) << '\n';
    }
    if (const auto* office = std::get_if<OfficePosition>(&state.position)) {
        output << "office " << static_cast<unsigned>(office->shelf) << ' ' << office->collection << ' ' << office->document
               << ' ' << office->document_y << ' ' << office->row << '\n';
    } else if (const auto* interview = std::get_if<InterviewPosition>(&state.position)) {
        output << (interview->closing ? "closing " : "interview ") << interview->disc << ' ' << interview->witness << ' '
               << interview->topic << ' ' << (interview->followup ? std::to_string(*interview->followup) : "start")
               << ' ' << interview->row << '\n';
    } else {
        const auto& verdict = std::get<VerdictPosition>(state.position);
        output << "verdict " << verdict.theft_asset << ' ' << verdict.homicide_asset << ' ' << verdict.viewed << '\n';
    }
    output << "documents " << state.history.documents.size();
    for (const auto document : state.history.documents) output << ' ' << document;
    output << "\nrecordings " << state.history.recordings.size() << '\n';
    for (const auto& recording : state.history.recordings) output << std::quoted(recording) << '\n';
    output << "answers " << state.history.answers.size() << '\n';
    for (const auto& answer : state.history.answers) {
        output << answer.disc << ' ' << answer.witness << ' ' << answer.topic << ' ' << answer.question << '\n';
    }
    output << "trial " << state.trial_entered << '\n';
    if (state.play) {
        const auto& play = *state.play;
        output << "play " << play.topic << ' ' << play.list_witnesses << ' ' << play.commands.size();
        for (auto command : play.commands) output << ' ' << command;
        output << '\n';
    }
    output.close();
    if (!output) throw std::runtime_error("Could not finish writing the case save");
    fs::rename(temporary, target);
}

} // namespace checkpoint
