// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mohawk.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <vector>

namespace story {

using Id = std::uint16_t;
using Rows = std::vector<mohawk::GadgetEntry>;

struct Question {
    bool initially_visible;
    Id prompt;
    Id topic;
    Id source;
    std::array<Id, 3> limits, replies;
    std::string label;
    [[nodiscard]] Id select(int value) const;
};

struct Reply {
    Id asset, next;
    int case_change, witness_change;
    Id office_news, trial_root, examination, report;
    Id defense, statement, cross, theft, murder;
    Id hide, reveal, effect;
};

struct Witness {
    Id side, initial;
    std::string name;
    std::vector<Id> topics;
};

struct Portrait {
    int x, y;
    Id foreground, background, palette;
    int shift;
};

struct Confirmation {
    std::string question;
    int x, y, yes_x, no_x, button_y;
};

struct DocumentLayout {
    int center_x, center_y, height;
    int exit_x, exit_y, rail_top, rail_bottom;
    int step, page;
};

struct ListLayout {
    int x, y, column_width, row_height;
    Id marker;
    int marker_x, marker_y;
};

struct MenuLayout {
    Id normal, hover, selected;
    int x, y;
    ListLayout entries;
};

struct Profile {
    DocumentLayout document;
    ListLayout clips, themes, questions, predictions_list;
    int play_all_x, play_all_y;
    int initial, cap, insufficient, hayes, hands, strong;
    std::uint32_t title_ms, credits_ms;
    std::array<Id, 3> title_buttons;
    std::array<std::array<Id, 2>, 2> answer_music;
    std::array<int, 4> adjustments;
    std::array<std::string, 3> opening;
    std::array<std::string, 4> predictions;
    std::array<Portrait, 3> interviews;
    std::array<Portrait, 6> testimony;
    std::array<Id, 3> interview_music;
    std::array<Id, 6> testimony_music;
    std::map<Id, Portrait> tapes;
    Portrait title, end_title, office, prediction, statement, courtroom;
    std::array<Confirmation, 3> confirmations;
    std::string yes, no;
    std::map<Id, Id> proof;
    std::map<std::pair<Id, Id>, Id> broadcasts;
    std::array<std::array<Id, 3>, 4> examination_order;
    std::set<Id> gun_proof, confrontation;
    Id simon_proof, ruby_correction, original_root, alternate_root;
};

struct Data {
    explicit Data(disc::Image& disc);
    Profile profile;
    std::map<Id, MenuLayout> menus;
    std::array<std::pair<Id, std::string>, 4> call_list;
    std::array<Witness, 6> witnesses;
    std::map<Id, std::string> topics;
    std::map<Id, std::array<Id, 2>> topic_rows;
    std::map<Id, Id> roots;
    std::map<Id, std::vector<Id>> sets;
    std::map<Id, Question> questions;
    std::map<Id, Reply> replies;
    std::map<Id, Rows> tables;

    [[nodiscard]] Id row(Id table, Id index = 0) const;
    [[nodiscard]] Id verdict(Id table, int score, const std::set<Id>& flags) const;
};

struct Clip {
    Id disc;
    Id asset;
    Id prompt = 0;
    bool operator==(const Clip&) const = default;
};

using Reel = std::vector<Clip>;
enum class Phase { office, prediction, opening, call = 4, prosecution, defense, result };
enum class Achievement {
    three_sides, surprise_witness, promises_kept, called_it, score_75, score_100,
    dismissed, verdict, acquitted, manslaughter, second_degree, first_degree
};
using Achievements = std::set<Achievement>;

// Stable input tokens in saved games. Questions use their archive IDs.
inline constexpr Id visit = 100, leave = 110, trial = 200, predict = 201;
inline constexpr Id opening_theft = 220, opening_jealousy = 230, submit_opening = 235;
inline constexpr Id call = 240, dismiss = 250, rest = 260;

struct Game {
    explicit Game(std::shared_ptr<const Data> source);
    std::shared_ptr<const Data> data;
    Phase phase = Phase::office;
    std::vector<Id> commands;
    // Derived from the history, including on resume. Only the player commits
    // these to the permanent collection once a turn has finished.
    Achievements achievements;
    int score;
    int active = -1;
    std::array<int, 6> values{};
    std::map<Id, Id> current;
    std::set<int> available;
    static constexpr Id unselected = 3;
    std::array<Id, 2> promises{unselected, unselected};
    Id prediction = 0, last_reply = 0;
    // The last nonzero ASET theme in this visit survives quiet replies and reloads.
    std::vector<Id> ruby_answers;
    Id theft_verdict = 0, murder_verdict = 0;
    Reel ending;
    bool directed_acquittal = false;
    bool defense_questioned = false;

    [[nodiscard]] bool in_court() const;
    [[nodiscard]] bool opening_ready() const { return promises[0] != unselected && promises[1] != unselected; }
    [[nodiscard]] bool no_questions() const { return phase == Phase::defense && !defense_questioned; }
    [[nodiscard]] std::size_t witness_number() const { return examined.size(); }
    [[nodiscard]] bool regular_called() const { return regular_witnesses != 0; }
    [[nodiscard]] bool looper_unlocked() const { return available.contains(3) || examined.contains(3); }
    [[nodiscard]] Id prompt(Id command) const;
    [[nodiscard]] std::optional<Id> transition_music(Id disc, Id asset) const;
    [[nodiscard]] bool has_questions(int witness) const;
    [[nodiscard]] std::vector<Id> choices(Id topic) const;
    [[nodiscard]] Id selected_reply(Id question) const;
    [[nodiscard]] Reel choose(Id command);
    void replay(std::span<const Id> history, bool legacy);
private:
    std::set<int> visited, departed, completed_topic;
    bool ruby_ended_visit = false;
    std::map<Id, bool> visibility;
    std::map<Id, Id> trial_roots, examinations;
    std::map<Id, std::set<Id>> statements, crosses, reports, office_news;
    std::set<Id> defense, theft, murder, facts, confrontation;
    std::set<int> examined;
    bool gun = false, simon = false, confession = false, hayes_called = false, james_called = false;
    int regular_witnesses = 0;

    void ask(Id id, Reel& reel);
    void leave_office_witness(Reel& reel);
    void prepare_defense(Id topic, const Reply& reply);
    void begin_prosecution(Reel& reel);
    void finish_witness(Reel& reel);
    void rest_case(Reel& reel);
    void next_defense(Reel& reel);
    void decide(Reel& reel);
};

} // namespace story
