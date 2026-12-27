// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "disc_case.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace routes {
using story::Id;

struct ReplyRoute {
    Id answer;
    std::vector<Id> commands;
};

inline std::vector<ReplyRoute> read_replies(const std::filesystem::path& path)
{
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Could not open the reply routes");
    std::vector<ReplyRoute> routes;
    std::set<Id> seen;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream row(line);
        auto& route = routes.emplace_back();
        if (!(row >> route.answer) || !seen.insert(route.answer).second)
            throw std::runtime_error("Invalid or duplicate reply test");
        Id command;
        while (row >> command) route.commands.push_back(command);
        if (!row.eof() || route.commands.empty() || route.commands.back() < 2000)
            throw std::runtime_error("Invalid route for reply " + std::to_string(route.answer));
    }
    if (input.bad() || routes.empty()) throw std::runtime_error("Could not read the reply routes");
    return routes;
}

inline constexpr Id ruby_office[]{100, 2003, 2004, 2015, 2019, 2027, 2060, 2066, 2078, 2081, 2084, 2096};
inline constexpr Id yvonne_office[]{101, 2587, 2589, 2595, 2600, 2603, 2554, 2556, 2560, 2563};
inline constexpr Id simon_office[]{102, 3001, 3003, 3073, 3097, 3083, 3085, 3040, 3042, 3045, 3048, 3059, 3061};
inline constexpr Id ruby_court[]{240, 2104, 2110, 2113, 2048, 2053, 2055, 2057, 2020, 2021};
inline constexpr Id yvonne_court[]{241, 2605, 2610, 2630, 2566, 2570, 2576, 2574, 2578, 2526, 2530, 2648, 2552};
inline constexpr Id simon_court[]{242, 3089, 3090, 3063, 3065, 3069, 3072, 3027, 3031, 3096};
inline constexpr Id looper_court[]{243, 3501, 3503, 3504, 3505};
inline constexpr Id no_promises[]{200, 204, 220, 230, 235};
inline constexpr Id ruby_correction[]{240, 2020, 2104, 2110, 2113, 2119};
inline constexpr Id yvonne_alternate[]{101, 2554, 2556, 2560, 2562, 2587, 2589, 2595, 2600, 2603};
inline constexpr Id yvonne_exception[]{241, 2605, 2610, 2630, 2564};
inline constexpr Id both_promises[]{200, 201, 222, 232, 235};

// Legal paths to three unusually narrow witness-value branches. The final
// question is separate so tests can save and inspect the value before asking.
inline constexpr Id ruby_high[]{
    100, 2003, 2004, 2015, 2027, 2037, 2041, 2045, 2060, 2065, 2075, 2081, 2084, 2096,
    200, 204, 220, 230, 235, 240, 2104, 2110, 2113};
inline constexpr Id yvonne_high[]{
    101, 2554, 2556, 2560, 2646, 2502, 2508, 2516, 2587, 2589, 2595, 2600, 2603,
    200, 204, 220, 230, 235, 241, 2526, 2530, 2648, 2552};
inline constexpr Id simon_low[]{
    102, 3073, 3097, 3040, 3042, 3082, 3001, 3110, 3111, 3045, 3048, 3059, 3061,
    200, 204, 220, 230, 235, 242};
} // namespace routes
