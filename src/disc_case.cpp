// SPDX-License-Identifier: GPL-3.0-only
#include "disc_case.hpp"

#include "sha256.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace story {
namespace {
using Bytes = std::span<const std::byte>;

void require(bool valid, const char* message = "Invalid game resource")
{
    if (!valid) throw std::runtime_error(message);
}

int byte(Bytes bytes, std::size_t at)
{
    require(at < bytes.size());
    return std::to_integer<int>(bytes[at]);
}

Id le(Bytes bytes, std::size_t at)
{
    return static_cast<Id>(byte(bytes, at) + 256 * byte(bytes, at + 1));
}

Id word(Bytes bytes, std::size_t index)
{
    return static_cast<Id>(256 * byte(bytes, index * 2) + byte(bytes, index * 2 + 1));
}

int signed_word(Bytes bytes, std::size_t index)
{
    const int n = word(bytes, index);
    return n >= 32768 ? n - 65536 : n;
}

std::string label(Bytes bytes, std::size_t start)
{
    require(start < bytes.size());
    const auto* s = reinterpret_cast<const char*>(bytes.data() + start);
    const std::string_view text(s, bytes.size() - start);
    const auto end = text.find('\0');
    require(end != std::string_view::npos);
    return std::string(text.substr(0, end));
}

std::vector<Id> ids(Bytes bytes)
{
    const auto count = word(bytes, 0);
    require(count && bytes.size() == 2 + 2u * count);
    std::vector<Id> result;
    for (int i = 1; i <= count; ++i) result.push_back(word(bytes, i));
    return result;
}

// The disc's uncompressed DEGREE.EX_ is data only. Fixed offsets below apply
// specifically to this release. Never run code or accept offsets from a save.
Profile read_profile(disc::Image& disc)
{
    auto file = disc.open_file("DEGREE.EX_");
    constexpr auto unsupported = "Unsupported DEGREE.EX_ on Disc 1. This build requires the English two-disc release.";
    require(file.size() == 612864, unsupported);
    std::vector<std::byte> raw(static_cast<std::size_t>(file.size()));
    require(file.read(raw) == raw.size(), unsupported);
    Sha256 hash;
    hash.update(raw);
    require(hash.hex_digest() == "68cc3833653e4b53545156ea5aa3cf9708cc7f76533ad072b6fb815c5b72b761", unsupported);
    const auto header = Bytes(raw).subspan(le(raw, 0x3c));
    const auto segment = [&](Id number) {
        const auto entry = le(header, 0x22) + 8u * (number - 1);
        return Bytes(raw).subspan(std::size_t(le(header, entry)) << le(header, 0x32), le(header, entry + 2));
    };
    const auto globals = segment(le(header, 0xe));
    const auto scoring = segment(22), question = segment(27), trial = segment(33);
    Profile p{};
    const auto duration = [&](Id number, int offset) {
        const auto code = segment(number);
        return le(code, offset) | (std::uint32_t(le(code, offset+2)) << 16);
    };
    p.title_ms = duration(19, 0x2f6);
    p.credits_ms = duration(14, 0x440);
    // The report control uses the runtime rectangle initialized at 11:09fa,
    // distinct from the larger rectangle cleared behind the control.
    const auto report = segment(11);
    p.document = {(le(globals, 0x8a) + le(globals, 0x8e))/2 - 15,
                  (le(globals, 0x8c) + le(globals, 0x90))/2, le(globals, 0x90) - le(globals, 0x8c),
                  le(globals, 0xc2e), le(globals, 0xc30), le(report, 0xa0e), le(report, 0xa1a),
                  byte(report, 0x791), byte(report, 0x80d)};
    const auto list = [&](int x, int y, int col, int row, int style) {
        return ListLayout{x, y, col, row, le(globals, style+4),
                          static_cast<std::int16_t>(le(globals, style+6)), static_cast<std::int16_t>(le(globals, style+8))};
    };
    p.clips = list(le(globals, 0x1be2), le(globals, 0x1be4), le(globals, 0x1be6), le(globals, 0x1be8), 0x1bea);
    p.play_all_x = le(globals, 0x1c0c);
    p.play_all_y = le(globals, 0x1c0e);
    p.predictions_list = list(le(globals, 0x167e), le(globals, 0x1680), 0, 24, 0x1682);
    // 32:0605 and 27:0548 implement the same row-to-point calculation.
    const auto rows = [&](Id number, int at, int style) {
        const auto code = segment(number);
        return list(le(code, at+16), le(code, at+25), 0, byte(code, at+23), style);
    };
    p.themes = rows(32, 0x605, 0x1cb2);
    p.questions = rows(27, 0x548, 0x19d4);
    p.answer_music[0] = {le(segment(4), 0x1569), le(segment(4), 0x158a)};
    p.answer_music[1] = {le(segment(4), 0x156e), le(segment(4), 0x158f)};
    for (int i = 0; i < 3; ++i) p.title_buttons[i] = le(globals, 0x148c + i*2);
    p.initial = le(segment(13), 0x1afd);
    p.cap = byte(segment(2), 0x2365);
    p.insufficient = byte(trial, 0xd7a);
    p.hayes = byte(trial, 0x23e1);
    p.hands = byte(trial, 0x23e6);
    p.strong = byte(trial, 0x331f);
    int index = 0;
    for (const auto at : {0x42a, 0x44c, 0x46e, 0x490}) {
        const int delta = byte(scoring, at);
        p.adjustments[index++] = delta < 128 ? delta : delta - 256;
    }
    for (auto at = 0x15d6; at < 0x15f6; at += 4) p.proof.emplace(le(globals, at), le(globals, at+2));
    for (auto at = 0x16b4; at < 0x16fc; at += 6) {
        p.broadcasts[{le(globals, at), le(globals, at+2)}] = le(globals, at+4);
    }
    for (int w = 0; w < 4; ++w) {
        for (int t = 0; t < 3; ++t) p.examination_order[w][t] = le(globals, 0x1c4e + w*8 + t*2);
    }
    for (auto at = 0x1d2a; at < 0x1d30; at += 2) p.gun_proof.insert(le(globals, at));
    p.confrontation = {le(segment(35), 0xe06), le(segment(35), 0xe11)};
    p.simon_proof = le(question, 0xb4d);
    p.ruby_correction = le(question, 0xb61);
    p.original_root = le(question, 0x1123);
    p.alternate_root = le(question, 0x112a);
    p.opening = {label(globals, 5635), label(globals, 5649), label(globals, 5657)};
    p.predictions = {label(globals, 5909), label(globals, 5920), label(globals, 5931), label(globals, 5944)};
    // 13:04e0 takes a six-word record. Alignment selects a four-pixel
    // horizontal correction for the slightly different backdrop widths.
    const auto portrait = [&](int offset) {
        const auto alignment = le(globals, offset + 10);
        require(alignment <= 2);
        return Portrait{le(globals, offset), le(globals, offset+2), le(globals, offset+4),
                        le(globals, offset+6), le(globals, offset+8), 4 - 4 * alignment};
    };
    p.title = portrait(0x1402);
    p.end_title = portrait(0x140e);
    p.office = portrait(0x1776);
    p.prediction = portrait(0x16fc);
    p.statement = portrait(0x1a98);
    p.courtroom = portrait(0x1a8c);
    for (int i = 0; i < 3; ++i) p.interviews[i] = portrait(0x1e38 + 12*i);
    for (int i = 0; i < 6; ++i) p.testimony[i] = portrait(0x1d88 + 12*i);
    for (int i = 0; i < 3; ++i) p.interview_music[i] = le(globals, 0x176a + 2*i);
    for (int i = 0; i < 6; ++i) p.testimony_music[i] = le(globals, 0x1d7c + 2*i);
    for (int i : {0, 1, 2, 4}) p.tapes.emplace(501+i, portrait(0x178e + 12*i));
    p.yes = label(globals, 0x10a9);
    p.no = label(globals, 0x10ad);
    constexpr int questions[]{0x10b0, 0x10d6, 0x10fe};
    for (int i = 0; i < 3; ++i) {
        const auto at = 0x1044 + 10*i;
        p.confirmations[i] = {label(globals, questions[i]), le(globals, at), le(globals, at+2),
                              le(globals, at+4), le(globals, at+6), le(globals, at+8)};
    }
    return p;
}

void append(Reel& reel, Id disc, int asset)
{
    if (asset) reel.push_back({disc, static_cast<Id>(asset)});
}

Id statement_table(Id topic)
{
    return static_cast<Id>(5175 + (topic / 500 - 8) * 5 + topic % 500);
}

Id examination_table(Id topic)
{
    return static_cast<Id>(5050 + (topic / 500 - 4) * 10 + topic % 500);
}

Id selected_row(const Data& data, Id table, const std::set<Id>& flags, bool high = false)
{
    Id target = 0;
    for (const auto index : flags) {
        if (const auto row = data.row(table, index)) {
            target = row;
            if (!high) break;
        }
    }
    return target ? target : data.row(table);
}
} // namespace

Id Question::select(int value) const
{
    for (int slot = 2; slot >= 0; --slot) {
        if (replies[slot] && value <= limits[slot]) return replies[slot];
    }
    throw std::runtime_error("No recorded answer for this question and score");
}

Data::Data(disc::Image& disc) : profile(read_profile(disc))
{
    mohawk::Archive shared(disc.open_file("RSRC1/SHARED.MHK"));
    for (Id id : {100, 110, 120, 200}) {
        const auto m = shared.read("MENU", id);
        require(m.size() == 28 && word(m, 8) > 0 && word(m, 5) < 640 && word(m, 6) <= 460);
        menus[id] = {word(m, 0), word(m, 1), word(m, 2), word(m, 3), word(m, 4),
                     {word(m, 5), word(m, 6), word(m, 7), word(m, 8), word(m, 9), signed_word(m, 10), signed_word(m, 11)}};
    }
    for (int i = 0; i < 4; ++i) {
        const auto m = shared.read("MITM", i == 3 ? 214 : 210+i);
        require(word(m, 0) >= 601 && word(m, 0) <= 604);
        call_list[i] = {word(m, 0) - 601, label(m, 2)};
    }
    for (const auto& entry : shared.resources()) {
        const auto id = entry.id;
        const auto& type = entry.type;
        if (type == "WITN") {
            const auto w = shared.read(type, id);
            require(id >= 2000 && id <= 4500 && id % 500 == 0);
            witnesses[id/500 - 4] = {word(w, 0), word(w, 1), label(w, 4), ids(shared.read("THST", id))};
        } else if (type == "THTR") {
            const auto t = shared.read(type, id);
            topics[id] = label(t, 8);
            topic_rows[id] = {word(t, 2), word(t, 3)};
            require(word(t, 2) < 3 && word(t, 3) < 3);
            if (word(t, 1)) roots[id] = word(t, 1);
        } else if (type == "GADG") {
            tables[id] = mohawk::read_gadget_entries(shared.read(type, id));
        } else if (type == "QSET") {
            sets[id] = ids(shared.read(type, id));
        } else if (type == "QUES") {
            const auto q = shared.read(type, id);
            questions[id] = {word(q, 0) != 0, word(q, 1), word(q, 3), word(q, 4),
                {word(q, 5), word(q, 6), word(q, 7)}, {word(q, 8), word(q, 9), word(q, 10)}, label(q, 22)};
        } else if (type == "ANSW") {
            const auto a = shared.read(type, id);
            require(a.size() == 34);
            replies[id] = {word(a, 0), word(a, 1), signed_word(a, 2), signed_word(a, 3),
                word(a, 4), word(a, 5), word(a, 6), word(a, 7), word(a, 8), word(a, 9), word(a, 10),
                word(a, 12), word(a, 13), word(a, 14), word(a, 15), word(a, 16)};
        }
    }
    // The public witness name in the trial menu differs from WITN:3500.
    witnesses[3].name = call_list.back().second;
    for (const auto& witness : witnesses) {
        require(!witness.topics.empty() && witness.topics.size() <= 3 && witness.initial <= profile.cap);
        for (auto topic : witness.topics) require(topics.contains(topic) && tables.contains(topic));
    }
    for (const auto& [id, set] : sets) {
        require(set.size() <= 3);
        for (auto q : set) require(questions.contains(q));
    }
    for (const auto& [id, q] : questions) {
        require(q.source == 1 || q.source == 2);
        for (auto a : q.replies) {
            if (!a) continue;
            const auto& reply = replies.at(a);
            require(reply.asset && (!reply.next || sets.contains(reply.next)));
        }
    }
}

Id Data::row(Id table, Id index) const
{
    const auto found = tables.find(table);
    if (found == tables.end() || index >= found->second.size()) return 0;
    return found->second[index].target;
}

Id Data::verdict(Id table, int score, const std::set<Id>& flags) const
{
    Id index = 0;
    for (const auto& band : tables.at(table)) {
        if (flags.contains(index) || score <= band.condition) return band.target;
        ++index;
    }
    throw std::runtime_error("Missing verdict band on Disc 1");
}

Game::Game(std::shared_ptr<const Data> source) : data(std::move(source)), score(data->profile.initial), current(data->roots)
{
    for (int w = 0; w < 6; ++w) values[w] = data->witnesses[w].initial;
}

bool Game::in_court() const
{
    return phase == Phase::call || phase == Phase::prosecution || phase == Phase::defense || phase == Phase::result;
}

std::vector<Id> Game::choices(Id topic) const
{
    std::vector<Id> result;
    if (active < 0 || !current.contains(topic) || !current.at(topic)) return result;
    const auto& list = data->witnesses.at(active).topics;
    if (std::ranges::find(list, topic) == list.end()) return result;
    for (auto id : data->sets.at(current.at(topic))) {
        if (visibility.contains(id) ? visibility.at(id) : data->questions.at(id).initially_visible) result.push_back(id);
    }
    return result;
}

bool Game::has_questions(int witness) const
{
    for (const auto topic : data->witnesses.at(witness).topics) {
        if (!current.contains(topic) || !current.at(topic)) continue;
        for (auto id : data->sets.at(current.at(topic))) {
            if (visibility.contains(id) ? visibility.at(id) : data->questions.at(id).initially_visible) return true;
        }
    }
    return false;
}

Id Game::selected_reply(Id question) const
{
    const auto& q = data->questions.at(question);
    return q.select(q.source == 1 ? score : values.at(active));
}

Id Game::prompt(Id command) const
{
    if (phase == Phase::prediction && command >= predict && command < predict + 4)
        return static_cast<Id>(1133 + command - predict);
    return data->questions.at(command).prompt;
}

// Music dispatched by 14:0ec6 outside the ASET resource. A zero means
// stop, while an absent value lets the preceding cue continue.
std::optional<Id> Game::transition_music(Id disc, Id asset) const
{
    if (disc == 1) {
        switch (asset) {
        case 40: return 1100;
        case 100: case 101: case 102: return data->profile.interview_music.at(asset-100);
        case 103: return data->profile.interview_music[2];
        case 140: case 141: case 142: case 5001: case 5011: case 5016: return 1101;
        case 110: case 111: case 112: case 214: case 215: case 5900: return 0;
        case 218: return 1102;
        case 220: return 1300;
        case 370:
            require(murder_verdict >= 5425 && murder_verdict <= 5428);
            return 1112 + murder_verdict - 5425;
        default: return std::nullopt;
        }
    }
    const auto& tracks = data->profile.testimony_music;
    switch (asset) {
    case 222: return 1204;
    case 229: case 440: case 441: case 442: return 1203;
    case 230: case 252: case 305: return 0;
    case 237: case 238: case 239: case 240: case 241: return 1201;
    case 242: case 243: case 244: case 245: return tracks.at(asset-242);
    case 253: case 310: case 345: return 1200;
    case 260: case 262: case 263: case 264: return 1301;
    case 320: case 321: return tracks.at(asset-320+4);
    case 340: case 341: case 350: return 1302;
    default:
        if (asset >= 500 && asset <= 537) return 0;
        return std::nullopt;
    }
}

void Game::prepare_defense(Id topic, const Reply& a)
{
    if (!a.defense) return;
    defense.insert(a.defense);
    const Id witness = data->row(5150, a.defense);
    if (witness != 4 && witness != 5) return;
    const auto& topics = data->witnesses[witness].topics;
    const auto match = std::ranges::find_if(topics, [&](Id t) { return data->topics.at(t) == data->topics.at(topic); });
    const auto target = match != topics.end() ? *match : topics.at(1);
    if (a.statement) statements[target].insert(a.statement);
    if (a.cross) crosses[target].insert(a.cross);
}

void Game::ask(Id id, Reel& reel)
{
    require(active >= 0, "Choose a witness first");
    Id branch = 0;
    for (const auto topic : data->witnesses[active].topics) {
        const auto visible = choices(topic);
        if (std::ranges::find(visible, id) != visible.end()) { branch = topic; break; }
    }
    require(branch != 0, "Question is not available in this case");
    if (phase == Phase::defense) defense_questioned = true;
    const auto& profile = data->profile;
    const auto& q = data->questions.at(id);
    last_reply = selected_reply(id);
    const auto& a = data->replies.at(last_reply);
    const Id disc = in_court() ? 2 : 1;
    reel.push_back({disc, a.asset, q.prompt});
    if (active == 0) ruby_answers.push_back(a.asset);
    score = std::clamp(score + a.case_change, 0, profile.cap);
    values[active] = std::clamp(values[active] + a.witness_change, 0, profile.cap);
    if (a.hide) visibility[a.hide] = false;
    if (a.reveal) visibility[a.reveal] = true;
    current[branch] = a.next;
    if (a.office_news) office_news[active].insert(a.office_news);
    if (a.trial_root) trial_roots[branch] = a.trial_root;
    if (a.effect == 1) {
        ruby_ended_visit = true;
        departed.insert(active);
        for (auto t : data->witnesses[active].topics) current[t] = 0;
        active = -1;
    }
    if (a.effect == 3 && current[2501] == profile.original_root) current[2501] = profile.alternate_root;
    if (!in_court()) {
        // A forced end to Ruby's visit clears all topics without finishing them.
        if (active >= 0 && !a.next) {
            completed_topic.insert(active);
            if (completed_topic.size() == profile.interviews.size()) achievements.insert(Achievement::three_sides);
        }
        if (active >= 0 && !has_questions(active)) leave_office_witness(reel);
        return;
    }
    if (phase == Phase::prosecution && active == 3) achievements.insert(Achievement::surprise_witness);
    if (a.examination) examinations[branch] = a.examination;
    if (a.report) {
        reports[active == 0 ? Id{2000} : branch].insert(a.report);
    }
    prepare_defense(branch, a);
    if (a.theft) theft.insert(a.theft);
    if (a.murder) murder.insert(a.murder);
    if (const auto it = profile.proof.find(last_reply); it != profile.proof.end()) facts.insert(it->second);
    if (profile.gun_proof.contains(last_reply)) gun = true;
    if (last_reply == profile.simon_proof) simon = true;
    if (last_reply == profile.ruby_correction) {
        current[2001] = 0;
        examinations.erase(2001);
    }
    if (a.effect == 2 && !examined.contains(3)) available.insert(3);
    if (profile.confrontation.contains(id)) confrontation.insert(id);
    if (confrontation.size() == 2) {
        confession = true;
        append(reel, 2, 345);
        append(reel, 2, 306);
        decide(reel);
    } else if (!has_questions(active)) {
        finish_witness(reel);
    }
}


void Game::leave_office_witness(Reel& reel)
{
    if (active >= 0 && departed.insert(active).second) append(reel, 1, 110 + active);
    active = -1;
}

void Game::begin_prosecution(Reel& reel)
{
    append(reel, 2, 222);
    if (promises[0]) append(reel, 2, 222 + promises[0]);
    if (promises[0] && promises[1]) append(reel, 2, 225);
    if (promises[1]) append(reel, 2, 225 + promises[1]);
    for (int asset : {228, 229, 230, 241}) append(reel, 2, asset);
    available = {0, 1, 2};
    current.clear();
    for (int w = 0; w < 4; ++w) {
        for (auto topic : data->witnesses[w].topics) current[topic] = data->row(topic, trial_roots[topic]);
    }
    phase = Phase::call;
}

void Game::finish_witness(Reel& reel)
{
    if (phase == Phase::defense) {
        append(reel, 2, 305);
        next_defense(reel);
        return;
    }

    const auto& topics = data->witnesses.at(active).topics;
    Reel cross;
    for (std::size_t i = 0; i < topics.size(); ++i) {
        const auto t = topics.at(data->profile.examination_order.at(active)[i]);
        const auto scene = data->row(examination_table(t), examinations[t]);
        append(cross, 2, scene);
        if (scene == 5728) append(cross, 2, 290);
    }
    append(reel, 2, cross.empty() ? 252 : 253);
    reel.insert(reel.end(), cross.begin(), cross.end());
    if (active < 3) {
        if (!cross.empty()) append(reel, 2, 255 + active);
        append(reel, 2, cross.empty() ? 260 : 262 + active);
        append(reel, 2, 440 + active);
        if (active == 0) {
            append(reel, 2, selected_row(*data, 3000, reports[2000], true));
        } else {
            const auto news = [&](int t) {
                const auto topic = topics.at(t);
                return selected_row(*data, topic + 3000, reports[topic], true);
            };
            if (active == 1) {
                if (news(2) == 522) append(reel, 2, 522);
                else for (int t : {0, 1, 2}) append(reel, 2, news(t));
            } else if (news(0) == 535 && news(1) == 532) {
                append(reel, 2, news(2));
            } else {
                append(reel, 2, news(1));
                append(reel, 2, news(0));
            }
        }
        ++regular_witnesses;
    }
    active = -1;
    phase = Phase::call;
    append(reel, 2, available.empty() ? 237 : 241 - regular_witnesses);
    if (available.empty()) rest_case(reel);
}

void Game::rest_case(Reel& reel)
{
    const auto& p = data->profile;
    if (score <= p.insufficient) {
        // 33:32a0 takes the directed-verdict branch before motive scoring.
        // There is no jury, defense or return to the witness selection.
        directed_acquittal = true;
        achievements.insert(Achievement::dismissed);
        phase = Phase::result;
        available.clear();
        active = -1;
        ending = {{2, 310}, {2, 311}};
        reel.insert(reel.end(), ending.begin(), ending.end());
        return;
    }
    if (promises[0] == 2 && promises[1] == 2 && facts.contains(0) && facts.contains(1))
        achievements.insert(Achievement::promises_kept);
    for (Id i = 0; i < 2; ++i) {
        if (!promises[i]) continue;
        const int delta = p.adjustments.at((facts.contains(i) ? 0 : 2) + promises[i] - 1);
        score = std::clamp(score + delta, 0, p.cap);
    }
    if (gun) {
        statements[4001].clear();
        crosses[4001].clear();
        if (score >= p.strong) {
            statements[4001].insert(1);
            crosses[4001].insert(1);
        } else if (simon) {
            statements[4001].insert(2);
        }
    }
    next_defense(reel);
}

void Game::next_defense(Reel& reel)
{
    const auto& p = data->profile;
    int witness = -1;
    if (!hayes_called && score >= p.hayes && !(score >= p.strong && gun)) {
        witness = 5;
        const Id t = score > p.hands ? 4502 : 4501;
        statements[t] = {1};
        crosses[t] = {1};
    } else {
        const auto& candidates = data->tables.at(5150);
        for (const auto index : defense) {
            if (index >= candidates.size()) continue;
            const auto [minimum, w] = candidates[index];
            if (score >= minimum && (w == 4 || w == 5) && !examined.contains(w)) {
                witness = w;
                break;
            }
        }
    }
    if (phase != Phase::defense) append(reel, 2, witness < 0 ? 300 : 301);
    if (witness < 0) {
        decide(reel);
        return;
    }
    active = witness;
    examined.insert(active);
    phase = Phase::defense;
    defense_questioned = false;
    if (active == 5) hayes_called = true;
    else james_called = true;
    append(reel, 2, 320 + active - 4);
    current.clear();
    for (const auto topic : data->witnesses[active].topics) {
        if (active == 5 && statements[topic].empty()) continue;
        append(reel, 2, selected_row(*data, statement_table(topic), statements[topic]));
        current[topic] = selected_row(*data, topic, crosses[topic]);
    }
    if (!has_questions(active)) {
        next_defense(reel);
        return;
    }
    append(reel, 2, 330);
}

void Game::decide(Reel& reel)
{
    active = -1;
    phase = Phase::result;
    if (!confession) append(ending, 2, (hayes_called || james_called) ? 341 : 340);
    append(ending, 2, 350);
    for (int asset : {450, 5900, 370}) append(ending, 1, asset);
    theft_verdict = data->verdict(5400, score, theft);
    if (theft_verdict == 5402) theft_verdict = 5400;
    murder_verdict = confession ? 5428 : data->verdict(5425, score, murder);
    if (theft_verdict == 5401 && murder_verdict == 5425) murder_verdict = 5426;
    append(ending, 1, theft_verdict);
    append(ending, 1, 372);
    append(ending, 1, murder_verdict);
    const Id grade = murder_verdict - 5425;
    achievements.insert(Achievement::verdict);
    // Use the announced verdict, after the evidence overrides and theft correction.
    static constexpr std::array outcomes{Achievement::acquitted, Achievement::manslaughter,
                                         Achievement::second_degree, Achievement::first_degree};
    achievements.insert(outcomes.at(grade));
    // Prediction zero is "No comment", even when the jury acquits.
    if (prediction && prediction == grade) achievements.insert(Achievement::called_it);
    // Only the final score counts. Testimony can still cost points at the cap.
    if (score >= 75) achievements.insert(Achievement::score_75);
    if (score == 100) achievements.insert(Achievement::score_100);
    append(ending, 1, 380 + grade);
    if (grade == 3) {
        append(ending, 1, 410);
    } else {
        Id news = data->profile.broadcasts.at({grade, prediction});
        const int extra = !facts.contains(2) ? 430 : !facts.contains(0) ? 431 : james_called ? 432 : 0;
        if (!extra) news = news == 415 ? 423 : news + 5;
        append(ending, 1, news);
        int mentioned = 0, supported = 0;
        for (Id i = 0; i < 2; ++i) {
            if (!promises[i]) continue;
            ++mentioned;
            if (facts.contains(i)) ++supported;
        }
        const auto report = !mentioned ? 1 : supported == mentioned ? 0 : 2;
        append(ending, 1, (extra ? 420 : 425) + report);
        append(ending, 1, extra);
    }
    reel.insert(reel.end(), ending.begin(), ending.end());
}

Reel Game::choose(Id command)
{
    constexpr auto invalid = "That action is not available at this point in the case";
    require(commands.size() < 4096 && phase != Phase::result, invalid);
    Reel reel;
    if (command >= 2000) {
        ask(command, reel);
    } else if (phase == Phase::office && command >= visit && command < visit + 3) {
        const auto w = command - visit;
        require(has_questions(w), invalid);
        if (active != w) {
            leave_office_witness(reel);
            active = w;
            ruby_answers.clear();
            if (visited.empty()) append(reel, 1, 140);
            if (visited.insert(w).second) {
                if (w) append(reel, 1, 140 + w);
                append(reel, 1, w == 2 && ruby_ended_visit ? 103 : 100 + w);
            }
        }
    } else if (command == leave && phase == Phase::office && active >= 0) {
        leave_office_witness(reel);
    } else if (command == trial && phase == Phase::office) {
        const bool from_interview = active >= 0;
        leave_office_witness(reel);
        for (Id w = 0; w < 3; ++w) append(reel, 1, selected_row(*data, 5000 + w, office_news[w]));
        append(reel, 1, from_interview ? 215 : 214);
        append(reel, 1, 218);
        phase = Phase::prediction;
    } else if (phase == Phase::prediction && command >= predict && command < predict + 4) {
        prediction = 3 - (command - predict);
        reel.push_back({1, static_cast<Id>(276 + prediction), prompt(command)});
        append(reel, 1, 220);
        append(reel, 1, 221);
        phase = Phase::opening;
    } else if (phase == Phase::opening && command >= opening_theft && command < opening_theft + 3) {
        promises[0] = command - opening_theft;
    } else if (phase == Phase::opening && command >= opening_jealousy && command < opening_jealousy + 3) {
        promises[1] = command - opening_jealousy;
    } else if (phase == Phase::opening && command == submit_opening && opening_ready()) {
        begin_prosecution(reel);
    } else if (phase == Phase::call && command >= call && command < call + 4) {
        const int w = command - call;
        require(available.erase(w) != 0, invalid);
        active = w;
        ruby_answers.clear();
        examined.insert(w);
        phase = Phase::prosecution;
        append(reel, 2, 242 + w);
    } else if (phase == Phase::call && command == rest && regular_called()) {
        rest_case(reel);
    } else if ((phase == Phase::prosecution || phase == Phase::defense) && command == dismiss) {
        if (no_questions()) {
            append(reel, 2, 344);
            next_defense(reel);
        } else {
            finish_witness(reel);
        }
    } else {
        throw std::runtime_error(invalid);
    }
    commands.push_back(command);
    return reel;
}

void Game::replay(std::span<const Id> history, bool legacy)
{
    // Version 3 advanced automatically on the second opening selection.
    // It also permitted further testimony after an unsuccessful early rest.
    // Preserve that testimony by omitting just that superseded early rest.
    for (std::size_t i = 0; i < history.size(); ++i) {
        const auto command = history[i];
        if (legacy && phase == Phase::opening && command >= 210 && command <= 212) {
            const bool first = promises[0] == unselected;
            (void)choose((first ? opening_theft : opening_jealousy) + command - 210);
            if (!first) (void)choose(submit_opening);
        } else if (legacy && phase == Phase::call && command == rest && regular_called() &&
                   score <= data->profile.insufficient && i+1 < history.size() &&
                   history[i+1] >= call && history[i+1] < call + 4 && available.contains(history[i+1] - call)) {
            continue;
        } else {
            (void)choose(command);
        }
    }
}

} // namespace story
