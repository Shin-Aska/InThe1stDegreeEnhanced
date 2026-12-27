// SPDX-License-Identifier: GPL-3.0-only
#include "story_routes.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace story;
using namespace routes;

void expect(bool ok, const std::string& what)
{
    if (!ok) throw std::runtime_error(what);
}

void reject(Game& g, Id query)
{
    const auto old = g.commands;
    try {
        (void)g.choose(query);
    } catch (const std::runtime_error&) {
        expect(g.commands == old, "Invalid action changed the case");
        return;
    }
    throw std::runtime_error("Accepted invalid action " + std::to_string(query));
}

void run(Game& g, std::span<const Id> commands)
{
    for (Id c : commands) (void)g.choose(c);
}

void assets(const Reel& reel, std::initializer_list<int> ids)
{
    if (std::ranges::equal(reel, ids, {}, &Clip::asset)) return;
    std::string actual;
    for (const auto& clip : reel) actual += " " + std::to_string(clip.asset);
    throw std::runtime_error("Unexpected scene order" + actual);
}

void uncommon_trials(const std::shared_ptr<Data>& d)
{
    const auto branch = [&](std::span<const Id> path, int value, Id question, Id answer, int movie) {
        Game g(d);
        run(g, path);
        expect(g.phase == Phase::prosecution && g.values.at(g.active) == value &&
               g.selected_reply(question) == answer, "Incorrect rare testimony threshold");
        const auto reel = g.choose(question);
        expect(g.last_reply == answer && reel.front().asset == movie, "Incorrect rare testimony scene");
        Game copy(d);
        copy.replay(g.commands, false);
        expect(copy.last_reply == answer && copy.current == g.current && copy.score == g.score &&
               copy.values == g.values, "Restoring rare testimony changed the branch");
    };
    branch(ruby_high, 100, 2012, 2015, 2020);
    branch(yvonne_high, 85, 2565, 2538, 2529);
    branch(simon_low, 25, 3063, 3040, 3044);

    Game ruby(d);
    run(ruby, ruby_office);
    run(ruby, no_promises);
    run(ruby, ruby_correction);
    expect(ruby.last_reply == 2119 && !ruby.current.at(2001) && ruby.current.at(2003) == 2060,
           "Ruby correction should withdraw her earlier topic");
    reject(ruby, 2125);
    assets(ruby.choose(dismiss), {252,260,440,504,240});

    Game yvonne(d);
    run(yvonne, yvonne_alternate);
    assets(yvonne.choose(trial), {111,5016,215,218});
    run(yvonne, std::span{no_promises}.subspan(1));
    run(yvonne, yvonne_exception);
    expect(yvonne.score == 0 && yvonne.last_reply == 2537 && yvonne.looper_unlocked(),
           "Yvonne's alternate testimony or score floor");
    assets(yvonne.choose(dismiss), {253,5701,5728,290,256,263,441,522,240});
    (void)yvonne.choose(243);
    assets(yvonne.choose(dismiss), {252,240});
    reject(yvonne, 243);
    (void)yvonne.choose(242);
    assets(yvonne.choose(dismiss), {252,260,442,530,239});
    assets(yvonne.choose(rest), {310,311});
}

// Only Simon's own answers change his value or his three topic roots.
// Project away news, verdict evidence and other witnesses. No answer in
// this release changes the visibility of a Simon question.
void simon_threshold(const std::shared_ptr<Data>& data)
{
    const auto& topics = data->witnesses[2].topics;
    expect(topics.size() == 3, "Unexpected Simon topics");
    for (const auto& [id, a] : data->replies) {
        for (Id q : {a.hide, a.reveal}) expect(q < 3000 || q >= 3500, "Simon visibility now matters");
    }
    for (const auto& [id, q] : data->questions)
        if (id >= 3000 && id < 3500) expect(q.source == 2, "Simon now depends on case score");
    std::set<std::array<int, 8>> seen;
    int low = 101, high = -1;
    const auto explore = [&](auto&& self, const Game& g) -> void {
        if (g.in_court() && g.active != 2) return;
        std::array<int, 8> key{g.in_court(), g.values[2]};
        Game court = g;
        if (!g.in_court()) {
            run(court, no_promises);
            (void)court.choose(call+2);
        }
        for (int i = 0; i < 3; ++i) {
            key[2+i] = g.current.at(topics[i]);
            key[5+i] = court.current.at(topics[i]);
        }
        if (!seen.insert(key).second) return;
        if (!g.in_court()) self(self, court);
        for (Id t : topics) {
            for (Id q : g.choices(t)) {
                if (q == 3063) {
                    low = std::min(low, g.values[2]);
                    high = std::max(high, g.values[2]);
                }
                Game next = g;
                (void)next.choose(q);
                self(self, next);
            }
        }
    };
    Game start(data);
    (void)start.choose(visit+2);
    explore(explore, start);
    const auto& q = data->questions.at(3063);
    expect(low == 25 && high == 100 && q.select(20) == 3041 && q.select(21) == 3040,
           "Simon's unobserved low reply changed");
    std::cout << seen.size() << " Simon states, question 3063 range " << low << " to " << high << '\n';
}

void graph(const Data& d, disc::Image& media, bool court, std::set<Id>& answers)
{
    const std::string n = court ? "2" : "1";
    mohawk::Archive audio(media.open_file("RSRC" + n + "/AUDIO" + n + ".MHK"));
    mohawk::Archive art(media.open_file("RSRC" + n + "/AL236_" + n + ".MHK"));
    mohawk::Archive assets(media.open_file("RSRC" + n + "/ASSETLI" + n + ".MHK"));
    std::vector<Id> pending;
    if (court) {
        for (const auto& [t, name] : d.topics)
            for (const auto& row : d.tables.at(t)) if (row.target) pending.push_back(row.target);
    } else {
        for (const auto& [t, root] : d.roots) pending.push_back(root);
        pending.push_back(d.profile.alternate_root);
    }
    std::set<Id> sets, questions;
    std::array<std::set<Id>, 3> themes;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (!sets.insert(id).second) continue;
        for (Id q : d.sets.at(id)) {
            if (!questions.insert(q).second) continue;
            const auto& prompt = d.questions.at(q);
            const auto bytes = audio.read("tWAV", prompt.prompt);
            expect(!mohawk::read_pcm_wave(bytes).samples.empty() && !prompt.label.empty(), "Empty prompt " + std::to_string(q));
            for (auto a : prompt.replies) {
                if (!a || !answers.insert(a).second) continue;
                const auto& reply = d.replies.at(a);
                if (reply.next) pending.push_back(reply.next);
                const auto steps = mohawk::read_scene_sequence(assets.read("ASET", reply.asset));
                expect(!steps.empty(), "Missing answer for " + std::to_string(q));
                const auto& start = steps.front();
                expect(start.movie && start.movie->poster && !start.layers.empty() &&
                       !art.read("tBMP", start.movie->poster).empty(), "Missing question cutaway");
                themes.at(start.music_variant).insert(reply.asset);
                for (const auto& step : steps) {
                    if (step.movie) expect(media.open_file("MOVIES" + n + "/" + step.movie->movie).size() > 0,
                                           "Missing movie " + step.movie->movie);
                    if (step.narration) expect(!audio.read("tWAV", *step.narration).empty(), "Missing narration");
                    for (const auto& layer : step.layers) {
                        expect(!art.read("tBMP", layer.artwork.bitmap).empty() &&
                               !art.read("tPAL", layer.artwork.palette).empty(), "Missing backdrop");
                    }
                }
            }
        }
    }
    std::cout << "Disc " << n << " verified " << sets.size() << " sets and " << questions.size() << " questions\n";
    expect(sets.size() == (court ? 90 : 88) && questions.size() == (court ? 143 : 170), "Wrong question graph");
    expect(themes[1].size() == (court ? 3 : 9) && themes[2].size() == (court ? 6 : 15) &&
           themes[0].size()+themes[1].size()+themes[2].size() == (court ? 91 : 112), "Wrong response themes");
}

void verify(const std::shared_ptr<Data>& d)
{
    expect(d->sets.size() == 178 && d->questions.size() == 313 && d->replies.size() == 363, "Shared archive changed");
    const auto& p = d->profile;
    const auto& doc = p.document;
    expect(doc.center_x == 305 && doc.center_y == 240 && doc.height == 472 &&
           doc.exit_x == 625 && doc.exit_y == 435 && doc.rail_top == 44 && doc.rail_bottom == 436 &&
           doc.step == 10 && doc.page == 47, "Unexpected report profile");
    expect(p.themes.x == 43 && p.themes.y == 385 && p.themes.row_height == 28 &&
           p.questions.x == 290 && p.questions.y == 388 && p.questions.row_height == 28 &&
           p.clips.marker_x == -16 && p.clips.marker_y == -4 && p.clips.column_width == 205 &&
           d->menus.at(100).entries.marker_x == -21 && d->menus.at(200).entries.row_height == 25 &&
           d->topic_rows.at(3001)[0] == 1 && d->topic_rows.at(2002)[1] == 0,
           "Unexpected disc control positions");
    expect(p.title_ms == 90000 && p.credits_ms == 10000 &&
           p.answer_music[0] == std::array<Id,2>{1108,1109} &&
           p.answer_music[1] == std::array<Id,2>{1207,1208}, "Unexpected scene profile");
    expect(p.initial == 10 && p.cap == 100 && p.insufficient == 17 && p.hayes == 26 && p.hands == 50 &&
           p.strong == 85 && p.adjustments == std::array{5,10,-2,-3}, "Unexpected scoring profile");
    const auto& q = d->questions.at(2041);
    expect(q.select(34) == 2126 && q.select(35) == 2037 && q.select(39) == 2037 && q.select(40) == 2036,
           "Three-way reply boundary");
    expect(d->verdict(5425, 40, {}) == 5425 && d->verdict(5425, 41, {}) == 5426 &&
           d->verdict(5425, 66, {}) == 5426 && d->verdict(5425, 67, {}) == 5427 &&
           d->verdict(5425, 100, {0}) == 5425, "Inclusive verdict ceilings or evidence override");
    Game start(d);
    expect(p.interview_music == std::array<Id,3>{1108,1111,1110} &&
           p.testimony_music == std::array<Id,6>{1207,1211,1209,1206,1210,1205}, "Witness tracks");
    expect(start.transition_music(2, 245) == 1206 && start.transition_music(2, 321) == 1205 &&
           start.transition_music(2, 310) == 1200 && start.transition_music(1, 214) == 0 &&
           start.transition_music(1, 100) == 1108 && start.transition_music(1, 103) == 1110 &&
           start.transition_music(1, 5900) == 0 && start.transition_music(2, 305) == 0 &&
           !start.transition_music(1, 2004), "Scene music transitions");
    reject(start, 2003);
    assets(start.choose(100), {140,100});
    expect(start.choices(2001) == std::vector<Id>{2003,2001}, "Question order");
    reject(start, 2004);
    auto first = start.choose(2003);
    expect(first == Reel{{1,2004,1002}} && start.values[0] == 33 && start.last_reply == 2000, "First answer");
    reject(start, 2003);
    assets(start.choose(leave), {110});
    expect(start.choose(100).empty() && start.choices(2001) == std::vector<Id>{2004,2002}, "Lost the office conversation");
    expect(start.choose(leave).empty(), "Repeated departure movie");
    Game expelled(d);
    for (Id c : {100,2001,2002,2006}) (void)expelled.choose(c);
    expect(!expelled.has_questions(0) && expelled.active == -1, "Ruby should end this visit");
    assets(expelled.choose(102), {142,103});
    Game alt(d);
    for (Id c : {101,2587,2588,2590}) (void)alt.choose(c);
    expect(alt.values[1] == 12 && alt.current.at(2501) == 2570 && alt.choices(2501) == std::vector<Id>{2651},
           "Alternate Yvonne questions");
    const auto from_visit = alt.choose(trial);
    expect(from_visit.at(from_visit.size()-2).asset == 215, "Interview transition");
    for (Id i = 0; i < 4; ++i) {
        Game edit(d);
        const auto enter = edit.choose(trial);
        expect(enter.at(enter.size()-2).asset == 214, "Desk transition");
        const auto predicted = edit.choose(predict+i);
        assets(predicted, {279-i,220,221});
        expect(predicted.front().prompt == 1133+i, "Missed spoken prediction");
        reject(edit, submit_opening);
        expect(edit.choose(232).empty(), "Premature opening");
        reject(edit, submit_opening);
        (void)edit.choose(220);
        (void)edit.choose(231);
        (void)edit.choose(222);
        reject(edit, 240);
        assets(edit.choose(submit_opening), {222,224,225,226,228,229,230,241});
        expect(edit.phase == Phase::call, "Opening failed to commit");
    }
    Game weak(d);
    run(weak, no_promises);
    reject(weak, rest);
    reject(weak, 243);
    (void)weak.choose(240);
    (void)weak.choose(dismiss);
    auto exhausted = weak;
    for (Id c : {241,250,242,250}) (void)exhausted.choose(c);
    expect(exhausted.directed_acquittal && exhausted.phase == Phase::result, "Automatic directed verdict");
    for (int score : {25,26,50,51,85}) {
        auto hayes = weak;
        hayes.score = score;
        (void)hayes.choose(rest);
        if (score == 25) {
            expect(hayes.phase == Phase::result && !hayes.directed_acquittal, "Hayes called below threshold");
        } else {
            expect(hayes.active == 5 && hayes.current.size() == 1 && hayes.current.contains(score > 50 ? 4502 : 4501),
                   "Incorrect Hayes topic at score " + std::to_string(score));
        }
    }
    auto boundary = weak;
    boundary.score = 17;
    assets(boundary.choose(rest), {310,311});
    boundary = weak;
    boundary.score = 18;
    boundary.promises = {2,2};
    expect(boundary.choose(rest).front().asset == 300 && !boundary.directed_acquittal && boundary.score == 12,
           "Eligibility must be tested before applying unsupported promises");
    const Achievements acquittal{Achievement::verdict, Achievement::acquitted};
    expect(boundary.achievements == acquittal, "Awarded unsupported motives or No comment");
    assets(weak.choose(rest), {310,311});
    expect(weak.achievements == Achievements{Achievement::dismissed} && exhausted.achievements == weak.achievements,
           "A directed ruling must count only as a dismissal");
    expect(weak.phase == Phase::result && weak.directed_acquittal && weak.available.empty() &&
           !weak.murder_verdict && !weak.theft_verdict && weak.ending == Reel{{2,310},{2,311}}, "Directed acquittal");
    reject(weak, rest);
    reject(weak, 241);
    Game old(d);
    constexpr Id continued[]{200,204,210,210,240,250,260,241,250,242,250};
    old.replay(continued, true);
    expect(old.commands == exhausted.commands && old.ending == exhausted.ending, "Legacy rest migration");
    Game partial(d);
    partial.replay(std::span{continued}.first(3), true);
    expect(partial.phase == Phase::opening && !partial.opening_ready() && partial.promises[0] == 0, "Legacy half opening");
    reject(partial, 211);

    Game acquit(d);
    run(acquit, ruby_office);
    run(acquit, no_promises);
    run(acquit, ruby_court);
    assets(acquit.choose(rest), {301,321,5220,330});
    expect(acquit.active == 5 && acquit.choices(4501).size() == 2, "Hayes at a low score");
    expect(acquit.no_questions() && acquit.choose(dismiss).front().asset == 344, "No questions for Hayes");
    expect(acquit.score == 38 && acquit.theft_verdict == 5400 && acquit.murder_verdict == 5425, "Acquittal");
    expect(acquit.achievements == acquittal, "No comment predicted an acquittal");

    Game lesser(d);
    run(lesser, yvonne_office);
    run(lesser, no_promises);
    run(lesser, yvonne_court);
    expect(lesser.available.contains(3), "Fourth witness was never called into the case");
    auto looper = lesser;
    (void)looper.choose(call+3);
    expect(looper.achievements.empty(), "Calling Looper alone should not count as questioning her");
    (void)looper.choose(3501);
    expect(looper.achievements == Achievements{Achievement::surprise_witness}, "Missed Looper testimony");
    (void)lesser.choose(rest);
    (void)lesser.choose(dismiss);
    expect(lesser.score == 34 && lesser.theft_verdict == 5401 && lesser.murder_verdict == 5426, "Manslaughter");
    expect(lesser.achievements == Achievements{Achievement::verdict, Achievement::manslaughter},
           "Missed the manslaughter outcome after the theft correction");
    expect(lesser.transition_music(1, 370) == 1113, "Verdict music");
    assets(lesser.ending, {341,350,450,5900,370,5401,372,5426,381,415,421,430});

    Game both(d);
    run(both, ruby_office);
    run(both, yvonne_office);
    Game perfect = both;
    auto incomplete = both;
    for (Id c : {102,3001,110}) (void)incomplete.choose(c);
    expect(incomplete.achievements.empty(), "An unfinished interview topic counted");
    run(perfect, simon_office);
    expect(perfect.achievements == Achievements{Achievement::three_sides}, "Missed the third interview");
    run(perfect, both_promises);
    run(perfect, ruby_court);
    run(perfect, yvonne_court);
    run(perfect, simon_court);
    run(perfect, looper_court);
    expect(perfect.score == 100 && perfect.phase == Phase::defense && perfect.active == 4, "Automatic rest at cap");
    expect(perfect.achievements == Achievements{Achievement::three_sides, Achievement::surprise_witness,
           Achievement::promises_kept}, "Wrong milestones after automatic rest");
    auto complete = perfect;
    (void)complete.choose(4028);
    (void)complete.choose(4044);
    const Achievements best{Achievement::three_sides, Achievement::surprise_witness, Achievement::promises_kept,
                            Achievement::verdict, Achievement::called_it, Achievement::first_degree,
                            Achievement::score_75, Achievement::score_100};
    expect(complete.achievements == best, "Wrong milestones for a perfect first-degree case");
    Game replayed(d);
    replayed.replay(complete.commands, false);
    expect(replayed.achievements == best, "Replayed commands lost an achievement");
    for (int score : {74,75,99,100}) {
        auto final = perfect;
        final.score = score;
        while (final.phase == Phase::defense) (void)final.choose(dismiss);
        expect(final.phase == Phase::result && final.score == score &&
               final.achievements.contains(Achievement::score_75) == (score >= 75) &&
               final.achievements.contains(Achievement::score_100) == (score == 100),
               "Wrong final score awards for " + std::to_string(score));
    }
    (void)perfect.choose(dismiss);
    expect(perfect.murder_verdict == 5427, "Score alone must not convict in the first degree");
    expect(perfect.achievements == Achievements{Achievement::three_sides, Achievement::surprise_witness,
           Achievement::promises_kept, Achievement::score_75, Achievement::score_100,
           Achievement::verdict, Achievement::second_degree}, "Wrong verdict or prediction with a perfect score");
    Game partial_case(d);
    run(partial_case, ruby_office);
    run(partial_case, yvonne_office);
    run(partial_case, simon_office);
    for (Id c : {200,202,220,230,235}) (void)partial_case.choose(c);
    run(partial_case, ruby_court);
    run(partial_case, yvonne_court);
    run(partial_case, simon_court);
    (void)partial_case.choose(rest);
    while (partial_case.phase == Phase::defense) (void)partial_case.choose(dismiss);
    expect(partial_case.achievements == Achievements{Achievement::three_sides, Achievement::verdict,
           Achievement::called_it, Achievement::second_degree, Achievement::score_75},
           "Unexpected awards for a correctly predicted second-degree verdict");

    run(both, both_promises);
    run(both, ruby_court);
    run(both, yvonne_court);
    run(both, looper_court);
    expect(both.score == 68, "Pre-rest score");
    for (int score : {59,60,84,85}) {
        auto defense = both;
        defense.score = score - 20;
        (void)defense.choose(rest);
        expect(defense.score == score && defense.active == (score >= 85 ? 4 : 5), "Hayes strong case boundary");
        if (defense.active == 5) {
            (void)defense.choose(dismiss);
            expect(defense.active == (score >= 60 ? 4 : -1), "James eligibility after Hayes");
        }
        if (defense.active == 4) expect(defense.no_questions(), "Defense witness inherited a previous question");
    }
    assets(both.choose(rest), {301,320,5206,5201,330});
    expect(both.achievements.contains(Achievement::promises_kept), "Missed supported motives on early rest");
    expect(both.score == 88 && both.active == 4, "Supported commitments or defense");
    (void)both.choose(4028);
    auto stop = both;
    expect(!stop.no_questions() && stop.choose(dismiss).front().asset == 305, "Finished defense witness");
    assets(both.choose(4044), {4018,345,306,350,450,5900,370,5401,372,5428,383,410});
    expect(both.score == 98 && both.phase == Phase::result && both.murder_verdict == 5428 &&
           both.ending.front().disc == 2 && both.ending.back().disc == 1, "First-degree ending and disc handoff");
    expect(both.achievements.contains(Achievement::score_75) && !both.achievements.contains(Achievement::score_100),
           "A first-degree conviction alone is not a perfect score");
    reject(both, 4044);
    expect(both.transition_music(1, 370) == 1115, "First degree music");
}

// One reproducible path to each observed answer. Verify that the command
// history alone reconstructs it, without injecting witness values or flags.
void replay_replies(const std::shared_ptr<Data>& data, const char* path, std::set<Id> expected)
{
    std::set<Id> seen, questions;
    for (const auto& [answer, commands] : read_replies(path)) {
        seen.insert(answer);
        Game g(data);
        for (auto command : commands) {
            const auto reel = g.choose(command);
            if (command < 2000) continue;
            questions.insert(command);
            expect(!reel.empty() && reel.front().asset == data->replies.at(g.last_reply).asset,
                   "Incorrect scene for question " + std::to_string(command));
        }
        expect(g.last_reply == answer, "Wrong final reply on route " + std::to_string(answer));
        Game copy(data);
        copy.replay(g.commands, false);
        expect(copy.last_reply == answer && copy.phase == g.phase && copy.score == g.score &&
               copy.values == g.values && copy.current == g.current && copy.ending == g.ending,
               "Replay diverged on route " + std::to_string(answer));
    }
    expected.erase(3041); // See simon_threshold.
    expect(expected == seen && questions.size() == data->questions.size(), "Incomplete reply coverage");
    std::cout << seen.size() << " distinct reply routes covering " << questions.size() << " questions\n";
}

// Exercise legal moves in different orders. Every emitted reel must resolve
// on its declared disc, including the news variants that follow testimony.
void sample_cases(const std::shared_ptr<Data>& data, disc::Image& first, disc::Image& second)
{
    mohawk::Archive one(first.open_file("RSRC1/ASSETLI1.MHK")), two(second.open_file("RSRC2/ASSETLI2.MHK"));
    std::mt19937 random(20261212);
    std::set<std::pair<Id,Id>> seen;
    int finished = 0, rejected = 0;
    for (int seed = 0; seed < 2048; ++seed) {
        Game g(data);
        auto act = [&](Id c) {
            for (auto clip : g.choose(c)) {
                if (!seen.emplace(clip.disc, clip.asset).second) continue;
                auto& archive = clip.disc == 1 ? one : two;
                auto& image = clip.disc == 1 ? first : second;
                const auto seq = mohawk::read_scene_sequence(archive.read("ASET", clip.asset));
                expect(!seq.empty(), "Empty case scene");
                for (const auto& s : seq) if (s.movie)
                    expect(image.open_file("MOVIES" + std::to_string(clip.disc) + "/" + s.movie->movie).size() > 0,
                           "Missing case movie");
            }
            expect(g.score >= 0 && g.score <= 100 && g.commands.size() < 300, "Bad score or endless questions");
        };
        const auto question = [&] {
            std::vector<Id> visible;
            for (auto topic : data->witnesses.at(g.active).topics)
                for (auto q : g.choices(topic)) visible.push_back(q);
            expect(!visible.empty(), "No visible questions for an active witness");
            return visible[random() % visible.size()];
        };
        for (Id w : {100,101,102}) {
            if (random() % 6 == 0) continue;
            act(w);
            while (g.active != -1 && random() % 20 != 0) act(question());
        }
        act(trial);
        act(predict + random()%4);
        act(opening_theft + random()%3);
        act(opening_jealousy + random()%3);
        act(submit_opening);
        while (g.phase != Phase::result) {
            if (g.phase == Phase::call) {
                if (g.regular_called() && random() % 6 == 0) act(rest);
                else {
                    expect(!g.available.empty(), "Stuck calling witnesses");
                    act(call + *std::next(g.available.begin(), random()%g.available.size()));
                }
            } else act(random()%17 == 0 ? dismiss : question());
        }
        if (g.directed_acquittal) ++rejected;
        else ++finished;
    }
    expect(finished && rejected, "Missing sample outcomes");
    std::cout << finished << " jury verdicts, " << rejected << " directed acquittals, " << seen.size() << " distinct scenes\n";
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 3 && argc != 4) throw std::runtime_error("Expected both discs and an optional reply route file");
    disc::Image first(argv[1]), second(argv[2]);
    auto data = std::make_shared<story::Data>(first);
    verify(data);
    uncommon_trials(data);
    simon_threshold(data);
    std::set<story::Id> answers;
    graph(*data, first, false, answers);
    graph(*data, second, true, answers);
    expect(answers.size() == 348, "Lost an answer branch");
    if (argc == 4) replay_replies(data, argv[3], answers);
    sample_cases(data, first, second);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
