// SPDX-License-Identifier: GPL-3.0-only
#include "courtroom_rules.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool result, const char* message)
{
    if (!result) throw std::runtime_error(message);
}

void verify_rules()
{
    const std::array roster{
        mohawk::InterviewWitness{1, "Witness 1", {{10, "Art Theft", {}}}},
        mohawk::InterviewWitness{2, "Witness 2", {{20, "Art Theft", {}}}},
        mohawk::InterviewWitness{3, "Witness 3", {{30, "Gun", {}}}},
        mohawk::InterviewWitness{4, "Witness 4", {{40, "Crime Scene", {}}}},
        mohawk::InterviewWitness{5, "Witness 5", {{50, "Letter", {}}}},
    };
    checkpoint::History record;
    record.documents = {350, 351, 352, 353};
    record.recordings = {"tape-1", "tape-2", "tape-3"};
    auto score = courtroom::score_case(record, roster);
    require(score.total() == 20 && !score.can_submit(), "Office research must stay capped and cannot replace testimony");

    record.documents.insert(356);
    record.answers = {{1, 2, 20, 201}, {2, 1, 10, 101}, {2, 1, 10, 101}};
    score = courtroom::score_case(record, roster);
    require(score.total() == 38 && score.can_submit() && !score.theft_proven(),
        "An interview or replay cannot supply a second theft witness");

    record.answers.push_back({2, 1, 10, 102});
    record.answers.push_back({2, 2, 20, 201});
    score = courtroom::score_case(record, roster);
    require(score.total() == 60 && score.theft_proven() && courtroom::theft_asset(score) == 5401,
        "Corroborating testimony and the gallery plan should support the theft verdict");
    record.documents.erase(356);
    require(courtroom::theft_asset(courtroom::score_case(record, roster)) == 5400,
        "Theft witnesses alone should leave the art theft charge unproven");

    record.answers.insert(record.answers.end(), {{2, 2, 20, 202}, {2, 3, 30, 301}, {2, 4, 40, 401}, {2, 5, 50, 501}});
    score = courtroom::score_case(record, roster);
    require(score.total() == 100 && score.witness_points == 48 && score.topic_points == 24,
        "A complete record can reach 100 and must stay within each category cap");

    const std::array bands{mohawk::GadgetEntry{40, 5425}, mohawk::GadgetEntry{66, 5426}, mohawk::GadgetEntry{100, 5427}};
    require(courtroom::homicide_asset(40, bands) == 5425 && courtroom::homicide_asset(41, bands) == 5426 &&
        courtroom::homicide_asset(66, bands) == 5426 && courtroom::homicide_asset(67, bands) == 5427 &&
        courtroom::homicide_asset(99, bands) == 5427 && courtroom::homicide_asset(100, bands) == 5428,
        "The authored verdict bands and the complete-record verdict must all be reachable");
    require(courtroom::homicide_outcome(5425).news_asset == 414 && courtroom::homicide_outcome(5426).news_asset == 411 &&
        courtroom::homicide_outcome(5427).news_asset == 413 && courtroom::homicide_outcome(5428).news_asset == 410,
        "Each verdict must select its matching closing newscast");
}

} // namespace

int main()
{
    try {
        verify_rules();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
