// SPDX-License-Identifier: GPL-3.0-only
#include "mohawk.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace {

using mohawk::SceneWait;

bool plays(const mohawk::SceneStep& step, std::string_view path)
{
    return step.movie && step.movie->movie == path;
}

void verify_scene_media(disc::Image& image, unsigned number, std::span<const mohawk::SceneStep> steps)
{
    const auto resources = "RSRC" + std::to_string(number) + '/';
    mohawk::Archive graphics(image.open_file(resources + "AL236_" + std::to_string(number) + ".MHK"));
    mohawk::Archive audio(image.open_file(resources + "AUDIO" + std::to_string(number) + ".MHK"));
    for (const auto& step : steps) {
        if (step.movie && image.open_file("MOVIES" + std::to_string(number) + '/' + step.movie->movie).size() == 0) {
            throw std::runtime_error("Empty authored movie");
        }
        if (step.narration) {
            const auto wave = audio.read("tWAV", *step.narration);
            if (mohawk::read_pcm_wave(wave).samples.empty()) throw std::runtime_error("Empty authored narration");
        }
        mohawk::IndexedPalette palette{};
        for (const auto& layer : step.layers) {
            mohawk::apply_palette(palette, graphics.read("tPAL", layer.artwork.palette));
        }
        for (const auto& layer : step.layers) {
            const auto bitmap = mohawk::decode_bitmap(graphics.read("tBMP", layer.artwork.bitmap));
            if ((layer.x || layer.y || layer.overlay) && (layer.x + bitmap.width > 640 || layer.y + bitmap.height > 480)) {
                throw std::runtime_error("A positioned bitmap exceeds the scene canvas");
            }
            if (layer.overlay && std::ranges::find(bitmap.pixels, 0) == bitmap.pixels.end()) {
                throw std::runtime_error("A news overlay is missing transparency");
            }
            for (const auto pixel : bitmap.pixels) {
                if (layer.overlay && pixel == 0) continue;
                if (!palette[pixel]) throw std::runtime_error("The authored scene is missing a palette color");
            }
        }
    }
}

void verify_closing_news(disc::Image& image, mohawk::Archive& assets)
{
    const std::array<std::uint16_t, 20> ids{
        410, 411, 412, 413, 414, 415, 416, 417, 418, 419, 420, 421, 422, 423, 425, 426, 427, 430, 431, 432};
    for (const auto id : ids) {
        const auto steps = mohawk::read_scene_sequence(assets.read("ASET", id));
        const auto& first = steps.at(0);
        if (first.layers.size() != 2 || first.layers[0].overlay || !first.layers[1].overlay ||
            first.layers[0].x != 44 || first.layers[0].y != 108 || first.layers[1].x != 347 ||
            !first.movie || !first.movie->movie.starts_with("CLOSNEWS/") ||
            first.movie->x != 44 || first.movie->y != 108 || first.wait != SceneWait::timer || steps.size() < 2) {
            throw std::runtime_error("Lost opening news placement or timed credit change");
        }
        verify_scene_media(image, 1, steps);
    }
    const auto double_reel = mohawk::read_scene_sequence(assets.read("ASET", 410));
    const auto& before_second_movie = double_reel.at(3);
    const auto& second_movie = double_reel.at(4);
    const auto& final_credit = double_reel.back();
    if (double_reel.size() != 8 || before_second_movie.wait != SceneWait::movie ||
        !plays(second_movie, "CLOSNEWS/410B.MOV") || second_movie.wait != SceneWait::timer ||
        second_movie.milliseconds != 7500 || final_credit.layers.at(0).artwork.bitmap != 11007 ||
        final_credit.movie || final_credit.wait != SceneWait::media) {
        throw std::runtime_error("Lost authored credits order across the two news movies");
    }
}

void verify_linked_answers(disc::Image& first, disc::Image& second, mohawk::Archive& shared, mohawk::Archive& first_assets,
    mohawk::Archive& second_assets)
{
    std::array<std::vector<mohawk::SceneStep>, 2> disc_actions;
    std::set<std::uint16_t> visited;
    std::size_t questions = 0;
    for (const auto& resource : shared.resources()) {
        if (resource.type != "QUES") continue;
        ++questions;
        const auto id = mohawk::read_interview_question(shared, resource.id).answer_asset;
        if (!visited.insert(id).second) continue;
        const auto has_asset = [id](const mohawk::Archive& archive) {
            return std::ranges::any_of(archive.resources(), [id](const auto& entry) {
                return entry.type == "ASET" && entry.id == id;
            });
        };
        const auto on_first = has_asset(first_assets);
        const auto on_second = has_asset(second_assets);
        if (on_first == on_second) throw std::runtime_error("The answer does not identify one disc asset");
        auto& archive = on_first ? first_assets : second_assets;
        auto& destination = disc_actions[on_first ? 0 : 1];
        auto actions = mohawk::read_scene_sequence(archive.read("ASET", id));
        std::ranges::move(actions, std::back_inserter(destination));
    }
    if (questions != 313 || visited.size() != 188) throw std::runtime_error("Lost linked answer scenes");
    verify_scene_media(first, 1, disc_actions[0]);
    verify_scene_media(second, 2, disc_actions[1]);
}

void verify_scenes(const std::filesystem::path& first, const std::filesystem::path& second)
{
    disc::Image office(first);
    mohawk::Archive assets(office.open_file("RSRC1/ASSETLI1.MHK"));
    mohawk::Archive shared(office.open_file("RSRC1/SHARED.MHK"));
    const auto intro = mohawk::read_scene_sequence(assets.read("ASET", 220));
    const auto continuation = mohawk::read_scene_sequence(assets.read("ASET", 221));
    if (intro.size() != 4 || intro[0].wait != SceneWait::timer || intro[0].milliseconds != 4000 ||
        intro[1].narration != 1127 || intro[1].wait != SceneWait::narration ||
        !plays(intro[2], "TRIALINT/220B.MOV") || !plays(intro[3], "TRIALINT/220C.MOV") ||
        continuation.size() != 4 || continuation[2].narration != 1128 || !plays(continuation[3], "TRIALINT/220G.MOV")) {
        throw std::runtime_error("Lost authored trial introduction order");
    }
    verify_scene_media(office, 1, intro);
    verify_scene_media(office, 1, continuation);

    const std::array<std::pair<std::uint16_t, std::uint16_t>, 3> verdict_artwork{{{380, 1005}, {381, 1006}, {382, 1009}}};
    for (const auto& [id, bitmap] : verdict_artwork) {
        const auto verdict = mohawk::read_scene_sequence(assets.read("ASET", id));
        const auto& narration = verdict.at(verdict.size() - 2);
        const auto& still = verdict.back();
        if (narration.narration != 1141 || narration.wait != SceneWait::timer || narration.milliseconds != 3000 ||
            still.layers.size() != 1 || still.layers.front().artwork.bitmap != bitmap ||
            still.narration || still.wait != SceneWait::narration) {
            throw std::runtime_error("Lost the timed verdict artwork change during narration");
        }
        verify_scene_media(office, 1, verdict);
    }
    const auto bands = mohawk::read_gadget_entries(shared.read("GADG", 5425));
    if (bands.size() != 3 || bands[0].condition != 40 || bands[1].condition != 66 || bands[2].condition != 100) {
        throw std::runtime_error("Lost authored verdict bands");
    }
    for (const auto entry : bands) {
        const auto result = mohawk::read_scene_sequence(assets.read("ASET", entry.target));
        verify_scene_media(office, 1, result);
    }
    verify_closing_news(office, assets);

    disc::Image court(second);
    mohawk::Archive proceedings(court.open_file("RSRC2/ASSETLI2.MHK"));
    const auto opening = mohawk::read_scene_sequence(proceedings.read("ASET", 222));
    if (opening.size() != 3 || !plays(opening.front(), "OPENSTMT/222A.MOV") || !plays(opening.back(), "OPENSTMT/222C.MOV")) {
        throw std::runtime_error("Lost authored courtroom opening order");
    }
    verify_scene_media(court, 2, opening);

    const auto mixed_answer = mohawk::read_scene_sequence(proceedings.read("ASET", 2515));
    if (mixed_answer.size() != 4 || mixed_answer[2].narration != 2106 ||
        mixed_answer[2].wait != SceneWait::narration || !plays(mixed_answer.back(), "YQARTTH/YA0015D.MOV")) {
        throw std::runtime_error("Lost narration between authored answer clips");
    }
    const auto timed_answer = mohawk::read_scene_sequence(proceedings.read("ASET", 4018));
    if (timed_answer.size() != 2 || !plays(timed_answer.front(), "JQGUN/JA0018.MOV") ||
        timed_answer.front().wait != SceneWait::timer || timed_answer.front().milliseconds != 1000 ||
        timed_answer.back().midi != 0 || !timed_answer.back().suspend_music || timed_answer.back().wait != SceneWait::media) {
        throw std::runtime_error("Lost concurrent timer and media completion for courtroom testimony");
    }
    const auto testimony = mohawk::read_scene_sequence(proceedings.read("ASET", 5657));
    if (testimony.size() != 3 || !plays(testimony[0], "RQARTTH/RT00022A.MOV") ||
        testimony[0].wait != SceneWait::timer || testimony[0].milliseconds != 1000 ||
        testimony[1].midi != 0 || !testimony[1].suspend_music || testimony[1].wait != SceneWait::movie || testimony[1].movie ||
        !plays(testimony[2], "RQARTTH/RT00022B.MOV")) {
        throw std::runtime_error("Lost the movie wait between testimony clips");
    }
    verify_scene_media(court, 2, testimony);
    for (auto* archive : {&assets, &proceedings}) {
        for (const auto& resource : archive->resources()) {
            if (resource.type != "ASET") continue;
            if (mohawk::read_scene_sequence(archive->read(resource.type, resource.id)).empty()) {
                throw std::runtime_error("An authored ASET has no scene steps");
            }
        }
    }
    verify_linked_answers(office, court, shared, assets, proceedings);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 3) throw std::runtime_error("Pass Disc 1 and Disc 2 (.cue or .iso)");
        verify_scenes(argv[1], argv[2]);
        std::cout << "Verified both ASET archives, including trial timing, verdicts, closing news, and 188 answer scenes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
