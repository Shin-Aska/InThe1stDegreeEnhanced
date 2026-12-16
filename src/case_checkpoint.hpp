// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace checkpoint {

enum class OfficeShelf { witnesses, tapes, documents };

struct DiscReference {
    std::uint16_t number;
    std::string asset_digest;
    std::filesystem::path path;
};

struct OfficePosition {
    OfficeShelf shelf = OfficeShelf::witnesses;
    std::uint16_t collection = 0;
    std::uint16_t document = 0;
    std::uint16_t document_y = 0;
    std::uint16_t row = 0;
};

struct InterviewPosition {
    std::uint16_t disc;
    std::uint16_t witness = 0;
    std::uint16_t topic = 0;
    // An absent set means the topic's starting choices. Set 0 means the topic ended.
    std::optional<std::uint16_t> followup;
    std::uint16_t row = 0;
    bool closing = false;
};

struct VerdictPosition {
    std::uint16_t theft_asset;
    std::uint16_t homicide_asset;
    bool viewed = false;
};

struct Answer {
    std::uint16_t disc;
    std::uint16_t witness;
    std::uint16_t topic;
    std::uint16_t question;
};

struct History {
    std::set<std::uint16_t> documents;
    std::set<std::string> recordings;
    std::vector<Answer> answers;
};

struct DiscPlay {
    std::vector<std::uint16_t> commands;
    std::uint16_t topic = 0;
    bool list_witnesses = true;
    bool legacy = false;
};

struct Case {
    std::string shared_digest;
    std::vector<DiscReference> discs;
    std::variant<OfficePosition, InterviewPosition, VerdictPosition> position;
    History history;
    bool trial_entered = false;
    std::optional<DiscPlay> play;
};

[[nodiscard]] Case load(const std::filesystem::path& path);
void save(const std::filesystem::path& path, const Case& state);

} // namespace checkpoint
