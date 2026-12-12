// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "case_checkpoint.hpp"
#include "mohawk.hpp"

namespace courtroom {

struct Score {
    int witness_points;
    int topic_points;
    int additional_points;
    int document_points;
    int research_points;
    int theft_witnesses;
    bool gallery_plan_reviewed;

    [[nodiscard]] bool can_submit() const { return witness_points > 0; }
    [[nodiscard]] bool theft_proven() const { return gallery_plan_reviewed && theft_witnesses >= 2; }
    [[nodiscard]] int total() const
    {
        return witness_points + topic_points + additional_points + document_points + research_points;
    }
};

[[nodiscard]] Score score_case(const checkpoint::History& history, std::span<const mohawk::InterviewWitness> roster);
[[nodiscard]] std::uint16_t homicide_asset(int score, std::span<const mohawk::GadgetEntry> bands);
[[nodiscard]] std::uint16_t theft_asset(const Score& score);

struct HomicideOutcome {
    std::string_view label;
    std::uint16_t news_asset;
};

[[nodiscard]] HomicideOutcome homicide_outcome(std::uint16_t verdict);

} // namespace courtroom
