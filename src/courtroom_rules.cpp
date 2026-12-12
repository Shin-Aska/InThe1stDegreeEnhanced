// SPDX-License-Identifier: GPL-3.0-only
#include "courtroom_rules.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace courtroom {

Score score_case(const checkpoint::History& history, std::span<const mohawk::InterviewWitness> roster)
{
    std::set<std::uint16_t> witnesses;
    std::set<std::uint16_t> theft_witnesses;
    std::set<std::uint16_t> theft_topics;
    for (const auto& witness : roster) {
        for (const auto& topic : witness.topics) {
            if (topic.title == "Art Theft") theft_topics.insert(topic.id);
        }
    }
    std::set<std::pair<std::uint16_t, std::uint16_t>> office_topics, courtroom_topics;
    std::set<std::tuple<std::uint16_t, std::uint16_t, std::uint16_t>> testimony;
    for (const auto& answer : history.answers) {
        if (answer.disc == 2) {
            witnesses.insert(answer.witness);
            if (theft_topics.contains(answer.topic)) theft_witnesses.insert(answer.witness);
            courtroom_topics.emplace(answer.witness, answer.topic);
            testimony.emplace(answer.witness, answer.topic, answer.question);
        } else if (answer.disc == 1) {
            office_topics.emplace(answer.witness, answer.topic);
        }
    }

    // A second distinct answer on the same subject earns the depth bonus.
    const auto additional = testimony.size() - courtroom_topics.size();
    const auto research = history.recordings.size() + office_topics.size();
    return {
        12 * static_cast<int>(std::min<std::size_t>(witnesses.size(), 4)),
        6 * static_cast<int>(std::min<std::size_t>(courtroom_topics.size(), 4)),
        4 * static_cast<int>(std::min<std::size_t>(additional, 2)),
        4 * static_cast<int>(std::min<std::size_t>(history.documents.size(), 3)),
        4 * static_cast<int>(std::min<std::size_t>(research, 2)),
        static_cast<int>(theft_witnesses.size()),
        history.documents.contains(356), // Floor plan of gallery/loft
    };
}

std::uint16_t homicide_asset(int score, std::span<const mohawk::GadgetEntry> bands)
{
    if (score < 0 || score > 100 || bands.empty() || bands.back().condition != 100) {
        throw std::runtime_error("The disc verdict table must cover scores through 100");
    }
    int previous_limit = -1;
    std::uint16_t result = 0;
    for (const auto& band : bands) {
        if (band.condition <= previous_limit || !band.target) {
            throw std::runtime_error("The disc verdict table contains an invalid band");
        }
        if (!result && score <= band.condition) result = band.target;
        previous_limit = band.condition;
    }
    // A complete record earns the separate first-degree verdict on the disc.
    return score == 100 ? 5428 : result;
}

std::uint16_t theft_asset(const Score& score)
{
    return score.theft_proven() ? 5401 : 5400;
}

HomicideOutcome homicide_outcome(std::uint16_t verdict)
{
    switch (verdict) {
    case 5425: return {"Not guilty", 414};
    case 5426: return {"Manslaughter", 411};
    case 5427: return {"Second-degree murder", 413};
    case 5428: return {"First-degree murder", 410};
    default: throw std::runtime_error("The disc has an unknown murder verdict");
    }
}

} // namespace courtroom
