// SPDX-License-Identifier: GPL-3.0-only
// Compiled only into test-story-player, in the player's translation unit.
// Exercise the real SDL event handler and both renderers' coordinate mapping.
#include "save_stage.hpp"
#include "story_routes.hpp"
#include <fstream>

namespace {
struct StoryDriver {
    using A = story::Action;
    using Id = story::Id;
    Player& player;
    fs::path output;
    bool capture;
    bool review_art = false;

    void require(bool ok, std::string why)
    {
        if (!ok) throw std::runtime_error(why + " [" + player.status_ + "]");
    }

    // Optional hardware test. Run with the two discs and SDL_AUDIO_DRIVER=dummy
    // to measure the real player loop without playing sound through the speakers.
    void benchmark(std::span<char*> movies, bool scenes)
    {
        if (scenes) {
            check(SDL_SetWindowSize(player.window_.get(),1920,1080), "Cannot size benchmark window");
            check(SDL_SyncWindow(player.window_.get()), "Cannot synchronize benchmark window");
            SDL_PumpEvents();
            int width = 0, height = 0;
            check(SDL_GetRenderOutputSize(player.renderer_.get(), &width, &height), "No benchmark output");
            std::cout << "Scene output " << width << "x" << height << std::endl;
        }
        std::ofstream report(output / "remastered-playback.csv");
        require(bool(report), "Cannot write playback timing");
        report << "movie,pts,work_ms,lateness_ms,audio_minus_video_ms,skipped,queued_ms,video_delay_ms,face_applied,"
                  "preparation_ms,small_portrait_applied,character_applied,redraw_applied,composited\n";
        const auto mode = player.video_filter_.mode();
        const bool smart = mode == cue::VideoMode::ai;
        require(player.video_filter_.neural() && !player.video_filter_.face_unavailable(), "GPU filter unavailable");
        std::cout << "SDL renderer " << SDL_GetRendererName(player.renderer_.get())
                  << ", audio driver " << SDL_GetCurrentAudioDriver() << std::endl;
        constexpr double byte_rate = cue::audio_rate * cue::audio_channels * sizeof(float);
        for (const std::string_view item : movies) {
            std::string path(item);
            std::optional<mohawk::MovieAsset> composition;
            if (scenes) {
                // Use the real aperture and backdrop. Opening the QuickTime
                // path by itself skips both for every non-tape movie.
                require(item.size()>2 && item[1]=='/' && (item[0]=='1'||item[0]=='2'),
                        "Expected disc/asset, for example 2/3505");
                auto* disc = find_disc(player.media_, item[0]-'0');
                require(disc!=nullptr, "Missing requested disc");
                mohawk::Archive assets(disc->image.open_file(disc->assets));
                const auto steps = mohawk::read_scene_sequence(assets.read("ASET",number<Uint16>(item.substr(2))));
                const auto found = std::ranges::find_if(steps, [](const auto& step) {
                    return step.movie && !step.movie->full_canvas && step.layers.size()==1 &&
                           !step.layers.front().overlay && !step.layers.front().x && !step.layers.front().y;
                });
                require(found!=steps.end(), "No movie over a still in "+path);
                composition = *found->movie;
                path = "MOVIES"+std::string(item.substr(0,1))+"/"+composition->movie;
            }
            const auto start = SDL_GetTicksNS();
            player.open_movie(path,false,composition);
            require(player.texture_ && player.audio_, "Expected timed movie with sound");
            require(!scenes || (player.background_ && player.movie_over_scene_), "Scene missing backdrop");
            const auto first_ready = SDL_GetTicksNS();
            std::size_t consumed = 0;
            std::size_t shown = 0;
            double preparation_ms = 0;
            do {
                if (shown) {
                    SDL_Event event;
                    if (SDL_WaitEventTimeout(&event, player.event_wait_ms()))
                        while (SDL_PollEvent(&event)) {}
                }
                const auto prior_pts = player.shown_time_;
                const auto before = shown ? SDL_GetTicksNS() : first_ready;
                if (shown) player.playback();
                player.render();
                check(SDL_RenderPresent(player.renderer_.get()), "Could not present frame");
                const auto after = SDL_GetTicksNS();
                require(player.video_filter_.mode() == mode && !player.video_filter_.face_unavailable(), "GPU filter dropped out");
                if (!smart && player.movie_kind_ == cue::MovieKind::travel)
                    require(player.video_filter_.travel_applied(), "Travel movie used the fallback filter");
                require(player.playhead() < player.movie_->duration()+3, "Audio stream did not drain");
                if (player.test_presentations_ == consumed) {
                    require(shown > 0, "No frame at time zero");
                    require(player.shown_time_ == prior_pts, "Prepared frame was shown early");
                    if (preparation_ms == 0 && !player.prepared_frame_.rgba.empty())
                        preparation_ms = (after-before)/1e6;
                    continue;
                }
                require(player.prepared_frame_.rgba.empty(), "Presented frame left stale pixels in the queue");
                const int queued = SDL_GetAudioStreamQueued(player.audio_.get());
                require(queued >= 0, "Cannot read the queued audio");
                const double sound = (double(player.movie_audio_bytes_) - queued) / byte_rate;
                const auto skipped = player.test_presentations_ - consumed - 1;
                const double pts = player.shown_time_;
                report << path << ',' << pts << ',' << preparation_ms + (after-before)/1e6 << ','
                       << (player.playhead()-pts)*1000 << ',' << (sound-pts)*1000 << ','
                       << skipped << ',' << queued*1000/byte_rate << ',' << player.video_delay_*1000
                       << ',' << player.video_filter_.face_applied() << ',' << preparation_ms
                       << ',' << player.video_filter_.small_portrait_applied()
                       << ',' << player.video_filter_.character_applied()
                       << ',' << player.video_filter_.redraw_applied()
                       << ',' << player.test_composited_ << '\n';
                preparation_ms = 0;
                consumed = player.test_presentations_;
                ++shown;
            } while (player.playing_);
            report.flush();
            std::cout << path << " first frame " << (first_ready-start)/1e6 << " ms, presented "
                      << shown << " of " << consumed << ", decoded audio "
                      << player.movie_audio_bytes_/byte_rate << " s" << std::endl;
            require(player.end_ && player.frames_.empty() && player.audio_finished(), "Premature playback end");
            const auto last = player.shown_time_;
            player.change_mode(cue::VideoMode::original);
            require(player.texture_->w == player.original_frame_.width, "Original size lost");
            player.change_mode(mode);
            require(player.shown_time_ == last && player.texture_->w == (smart ? 2 : 6)*player.original_frame_.width &&
                    !player.playing_, "Mode switch moved the paused movie");
            const bool face = player.video_filter_.face_applied();
            const bool small = player.video_filter_.small_portrait_applied();
            require(!smart || !small, "Smart Upscale ran a 6x portrait pass");
            player.change_mode(smart ? cue::VideoMode::remastered : cue::VideoMode::ai);
            require(player.video_filter_.face_applied() == face && !player.video_filter_.face_unavailable() &&
                    player.shown_time_ == last && !player.playing_, "Mode switch changed the paused face match");
            require(smart || !player.video_filter_.small_portrait_applied(), "6x portrait leaked into Smart Upscale");
            player.change_mode(mode);
            require(player.video_filter_.small_portrait_applied() == small, "Paused portrait processing changed");
        }

        const auto& cache = player.artwork_.stats();
        std::cout << "Movie backdrops " << cache.neural << ", cache hits " << cache.hits
                  << ", fallback " << cache.fallback << ", bytes " << cache.bytes << std::endl;
        require(cache.bytes<=cue::ArtRenderer::budget && cache.fallback==0, "Backdrop cache failure");

        // Replay two isolated delays after timing has ended, without relying
        // on a particular OS scheduling pause during the benchmark.
        const double start = player.shown_time_ + 1;
        const auto queue = [&](int n) {
            auto frame = player.original_frame_;
            frame.seconds = start + n / 15.;
            player.frames_.push_back(std::move(frame));
        };
        queue(0);
        queue(1);
        player.prepared_frame_ = player.video_filter_.apply(player.frames_.front());
        player.present_frames(start + .075);
        require(player.shown_time_ == start && player.frames_.size() == 1 &&
                player.prepared_frame_.rgba.empty(), "Short delay dropped a prepared frame");
        player.present_frames(start + .085);
        require(player.shown_time_ == start + 1/15. && player.frames_.empty(), "Did not recover next tick");
        queue(2);
        queue(3);
        queue(4);
        player.prepared_frame_ = player.video_filter_.apply(player.frames_.front());
        player.present_frames(start + .280);
        require(player.shown_time_ == start + 4/15. && player.frames_.empty() &&
                player.prepared_frame_.rgba.empty(), "Large stall kept an outdated picture");
    }

    static void check_view_settings(const fs::path& directory)
    {
        using enum cue::VideoMode;
        const storage::SaveStage scratch(directory / "view-test");
        const auto file = scratch.directory / "save";
        {
            Player first({}, file);
            StoryDriver ui{first, directory, false};
            ui.require(first.settings_.video == ai &&
                       first.video_filter_.mode() == soft && first.video_filter_.ai_unavailable(),
                       "First launch should request Smart Upscale and fall back on the dummy driver");
            ui.require(!fs::exists(file), "Fallback changed the preference on disk");
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.require(!first.pending_, "Save offered to write an empty case");
            const auto prior = first.status_;
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.key(SDLK_O, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {fs::path{}});
            ui.require(!first.panel_pause_ && !first.pending_ && !fs::exists(file) && first.status_ == prior,
                       "Cancelling Load changed the player");
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {scratch.directory / "missing.in1d"});
            ui.require(!first.panel_pause_ && !first.pending_ && first.status_ == "Could not open the case save",
                       "Failed load left a picker open");
            // An office checkpoint with only a trial disc cannot start a case.
            const auto incomplete = scratch.directory / "incomplete.in1d";
            checkpoint::Case state;
            state.shared_digest = std::string(64, 'a');
            state.discs.push_back({2, std::string(64, 'b'), "trial.iso"});
            state.play.emplace();
            checkpoint::save(incomplete, state);
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {incomplete});
            ui.require(!first.pending_ && !first.panel_pause_ && first.status_ == "The saved game needs Disc 1",
                       "Incomplete case treated as a pending disc selection");
            fs::remove(incomplete);
            ui.require(std::size(view_items) == 8 && view_items[6].action == Action::ai &&
                       view_items[7].action == Action::remastered && std::string_view(view_items[7].title) == "Neural Restoration",
                       "Unexpected View menu entries");
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_END);
            ui.require(first.menu_ == 2 && first.dropdown(first.menu_).w >=
                       24 + first.bar_width(view_items[7].title) + 8 + first.bar_width("Active") + 13,
                       "Neural Restoration overlaps the active indicator");
            ui.require(first.menu_row_ == 7 && first.menu_item(310, menu_height + menu_padding +
                       8.5f * menu_row_height) == -1, "Removed controls still respond to input");
            ui.key(SDLK_UP);
            ui.key(SDLK_RETURN);
            ui.require(cue::ViewSettings::load(file).video == ai, "Could not select Smart Upscale");
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_END);
            ui.key(SDLK_RETURN);
            ui.require(cue::ViewSettings::load(file).video == remastered &&
                       first.video_filter_.remastered_unavailable() && first.video_filter_.mode() == soft,
                       "Neural Restoration did not retain its preference after fallback");
        }
        std::ofstream(file, std::ios::app) << "denoise=off\nface_detail=off\n";
        {
            Player first({}, file);
            StoryDriver ui{first, directory, false};
            ui.require(first.video_filter_.remastered_unavailable() && !first.video_filter_.ai_unavailable() &&
                       first.settings_.video == remastered, "Neural Restoration did not retry on restart");
            first.action(Action::soft);
            ui.key(SDLK_F11);
            std::ifstream input(file);
            std::string line;
            while (std::getline(input, line))
                ui.require(!line.starts_with("denoise=") && !line.starts_with("face_detail="),
                           "Retired enhancement settings were saved");
        }
        {
            Player second({}, file);
            StoryDriver ui{second, directory, false};
            ui.require(second.video_filter_.mode() == soft && !second.video_filter_.ai_unavailable() &&
                       (SDL_GetWindowFlags(second.window_.get()) & SDL_WINDOW_FULLSCREEN),
                       "View settings did not survive restart");
            ui.key(SDLK_F11);
            second.action(Action::original);
        }
        {
            Launch options;
            options.video = soft;
            Player temporary(options, file);
            StoryDriver ui{temporary, directory, false};
            ui.require(temporary.video_filter_.mode() == soft, "Session override ignored");
        }
        {
            Player restored({}, file);
            StoryDriver ui{restored, directory, false};
            ui.require(restored.video_filter_.mode() == original &&
                       !(SDL_GetWindowFlags(restored.window_.get()) & SDL_WINDOW_FULLSCREEN),
                       "A launch override overwrote a saved preference");
        }
        std::ofstream(file) << "video=unknown\ndenoise=invalid\nface_detail=invalid\nunknown=ignored\n";
        const auto defaults = cue::ViewSettings::load(file);
        if (defaults.video != ai || defaults.fullscreen)
            throw std::runtime_error("Bad preferences did not recover the defaults");
    }

    void pick(FileSelection purpose, int disc, std::vector<fs::path> paths)
    {
        require(player.pending_ && player.pending_->purpose == purpose && player.pending_->number == disc,
                "Unexpected file prompt");
        std::vector<std::u8string> names;
        for (const auto& path : paths) names.push_back(path.u8string());
        std::vector<const char*> files;
        for (const auto& name : names) files.push_back(reinterpret_cast<const char*>(name.c_str()));
        files.push_back(nullptr);
        selected_files(new std::shared_ptr<Selection>(player.pending_), files.data(), 0);
        player.finish_selection();
    }

    static void check_disc_formats(const fs::path& directory, const Launch& launch)
    {
        // Synthetic discs have a catalog but no story. Use the normal trial handoff to attach the other disc.
        const auto file = directory / "discs.ini";
        Player game(launch, {}, file);
        StoryDriver ui{game, directory, false};
        const std::array paths{launch.disc, launch.additional_disc};
        game.open_discs(std::span{paths}.first(launch.additional_disc.empty() ? 1 : 2), OpenMode::preview);
        auto& selected = *game.media_.front();
        ui.require(game.require_case_disc(selected, selected.number == 1 ? 2 : 1, FileSelection::story_trial),
                   "Failed to pair game discs");
        game.remember_discs();
    }

    static void check_disc_paths(const fs::path& directory, const fs::path& source1, const fs::path& source2)
    {
        const storage::SaveStage scratch(directory / "paths");
        const auto file = scratch.directory / "save";
        const auto first = scratch.directory / u8"Office = café.cue";
        const auto second = scratch.directory / "other folder" / u8"Trial 二.cue";
        fs::create_directory(second.parent_path());
        // Relocate only tiny CUEs. Both reference the user's original images in place.
        const auto link = [](const fs::path& path, const fs::path& source) {
            const disc::Image image(source);
            const auto filename = image.image_path().generic_u8string();
            std::ofstream(path) << "FILE \"" << std::string(filename.begin(), filename.end())
                                << "\" BINARY\n TRACK 01 MODE1/" << image.sector_size() << "\n INDEX 01 00:00:00\n";
        };
        link(first, source1);
        link(second, source2);
        Launch launch;
        launch.video = cue::VideoMode::original;
        launch.case_file = scratch.directory / "case.in1d";
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.open_saved_discs();
            ui.pick(FileSelection::open_media, 0, {first});
            ui.pick(FileSelection::setup_other, 2, {first});
            ui.require(!fs::exists(file) && game.media_.empty(), "Duplicate CUEs accepted");
            ui.pick(FileSelection::setup_other, 2, {second});
            ui.require(!game.pending_ && game.story_playing() && cue::DiscPaths::load(file) == cue::DiscPaths{first, second},
                       "Separate CUE locations were not saved");
            game.new_case();
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.require(checkpoint::load(launch.case_file).discs.size() == 1, "Office save requires both discs");
        }
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.open_saved_discs();
            ui.require(game.story_playing() && !game.pending_ && game.media_.size() == 1, "Restart did not load Disc 1 alone");
            game.resume_case();
            game.story_choice(story::trial);
            ui.require(game.story_playing() && !game.pending_ && game.media_.size() == 2, "Trial did not auto-load Disc 2");
            ui.key(SDLK_S);
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.require(checkpoint::load(launch.case_file).discs.size() == 2, "Trial save missing its second disc");
        }
        const auto moved = second.parent_path() / "relocated.cue";
        fs::rename(second, moved);
        check_case_files(directory, first, launch.case_file, moved);
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.open_saved_discs();
            ui.require(!game.pending_ && game.story_playing(), "Missing trial disc blocked startup");
            const auto trial = checkpoint::load(launch.case_file);
            auto office = trial;
            office.play->commands.clear();
            checkpoint::save(launch.case_file, office);
            game.resume_case();
            ui.require(!game.pending_ && game.story_->game.phase == story::Phase::office && !game.story_playing(),
                       "Old two-disc office save required the trial disc");
            checkpoint::save(launch.case_file, trial);
            game.story_choice(story::trial);
            ui.pick(FileSelection::story_trial, 2, {});
            ui.require(game.story_->game.phase == story::Phase::office && !game.pending_, "Cancel lost office state");
            game.story_choice(story::trial);
            ui.pick(FileSelection::story_trial, 2, {first});
            ui.require(cue::DiscPaths::load(file).second == second, "Rejected disc overwrote the last good path");
            ui.pick(FileSelection::story_trial, 2, {moved});
            ui.require(game.story_playing() && cue::DiscPaths::load(file).second == moved, "Trial did not continue after repair");
        }
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.resume_case();
            ui.require(!game.pending_ && game.story_ && game.story_->game.phase == story::Phase::prediction,
                       "Old save did not use the new Disc 2 path");
        }
        {
            const storage::SaveStage empty(directory / "fresh");
            Player game(launch, {}, empty.directory / "save");
            StoryDriver ui{game, directory, false};
            game.resume_case();
            ui.pick(FileSelection::resume_disc, 2, {first});
            ui.require(!game.story_ && !fs::exists(game.disc_file_), "Mismatched replacement accepted");
            ui.pick(FileSelection::resume_disc, 2, {moved});
            ui.require(!game.pending_ && game.story_ && game.story_->game.phase == story::Phase::prediction &&
                       cue::DiscPaths::load(game.disc_file_) == cue::DiscPaths{first, moved},
                       "Resume did not finish after replacing the missing trial disc");
        }
        const auto replacement = scratch.directory / "replacement.cue";
        fs::rename(first, replacement);
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.open_saved_discs();
            ui.pick(FileSelection::open_media, 1, {replacement});
            ui.require(game.story_playing() && cue::DiscPaths::load(file) == cue::DiscPaths{replacement, moved},
                       "Repairing Disc 1 lost Disc 2");
        }
        const auto nearby = scratch.directory / "1stDEGREE2.CUE";
        fs::rename(moved, nearby);
        {
            Player game(launch, {}, file);
            StoryDriver ui{game, directory, false};
            game.open_saved_discs();
            game.new_case();
            game.story_choice(story::trial);
            ui.require(!game.pending_ && game.story_playing() && cue::DiscPaths::load(file).second == nearby,
                       "Failed to recover from the neighboring CUE");
        }
        fs::remove(nearby);
        fs::remove(replacement);
        fs::remove(second.parent_path());
        fs::remove(launch.case_file);
    }

    static void check_case_files(const fs::path& directory, const fs::path& first, const fs::path& trial,
                                 const fs::path& moved)
    {
        const storage::SaveStage scratch(directory / "case-files");
        const auto prefs = scratch.directory / "save";
        const auto original = scratch.directory / "case.in1d";
        const auto branch = scratch.directory / u8"Other cases" / u8"Report café 二.IN1D";
        const auto recent = scratch.directory / "last-case.txt";
        Launch launch;
        launch.video = cue::VideoMode::original;
        {
            Player game(launch, prefs);
            StoryDriver ui{game, directory, false};
            game.open_discs(std::array{first});
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.key(SDLK_S); // Input cannot skip a scene while a picker is open.
            ui.require(!game.playing_ && game.story_playing(), "Save did not hold playback");
            ui.pick(FileSelection::save_case, 0, {});
            ui.require(game.playing_ && !game.panel_pause_ && !fs::exists(original) && !fs::exists(recent),
                       "Cancelling Save wrote a file or stalled the scene");
            ui.key(SDLK_SPACE);
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {});
            ui.require(!game.playing_, "Cancelling Load started paused playback");
            ui.key(SDLK_S);
            ui.require(game.title_, "Missing title after skipping startup");
            ui.key(SDLK_L);
            ui.pick(FileSelection::load_case, 0, {});
            ui.click(A::resume);
            ui.pick(FileSelection::load_case, 0, {});
            ui.require(game.title_ && !game.panel_pause_, "Cancelling Load left the title");

            ui.key(SDLK_N, SDL_KMOD_CTRL);
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.pick(FileSelection::save_case, 0, {scratch.directory / "case"});
            ui.require(fs::is_regular_file(original) && game.case_save_path() == original, "Missing default extension");
            ui.click(A::documents);
            ui.click(A::document);
            ui.pointer(SDL_EVENT_MOUSE_BUTTON_UP, 42, 20);
            ui.pointer(SDL_EVENT_MOUSE_BUTTON_UP, 63, menu_height+menu_padding+3.5f*menu_row_height);
            ui.pick(FileSelection::save_case, 0, {branch});
            ui.require(game.case_save_path() == branch && checkpoint::load(branch).history.documents.size() == 1 &&
                       checkpoint::load(original).history.documents.empty(), "Saving a second case changed the first");
            ui.key(SDLK_S, SDL_KMOD_CTRL);
            ui.pick(FileSelection::save_case, 0, {branch / "blocked.in1d"});
            ui.require(game.case_save_path() == branch && !game.pending_ && !game.panel_pause_ && game.office_->document,
                       "Failed save changed the last path or lost the report");
        }
        {
            Player game(launch, prefs);
            StoryDriver ui{game, directory, false};
            ui.require(game.case_save_path() == branch, "Last successful save was lost on restart");
            game.resume_case();
            ui.require(game.office_ && game.office_->document, "Startup resume missed the selected report");
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {recent});
            ui.require(game.office_->document && game.case_save_path() == branch && !game.pending_,
                       "Invalid case replaced the live game or reopened a disc picker");
            ui.pointer(SDL_EVENT_MOUSE_BUTTON_UP, 42, 20);
            ui.pointer(SDL_EVENT_MOUSE_BUTTON_UP, 63, menu_height+menu_padding+4.5f*menu_row_height);
            ui.pick(FileSelection::load_case, 0, {original});
            ui.require(!game.office_->document && game.history_.documents.empty() && last_case(prefs) == original,
                       "File menu did not load the earlier case");
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {trial});
            ui.pick(FileSelection::resume_disc, 2, {});
            ui.require(!game.panel_pause_ && game.story_->game.phase == story::Phase::office && last_case(prefs) == original,
                       "Cancelling the disc prompt lost the open case");
            ui.key(SDLK_L, SDL_KMOD_CTRL);
            ui.pick(FileSelection::load_case, 0, {trial});
            ui.pick(FileSelection::resume_disc, 2, {first});
            ui.require(game.panel_pause_ && last_case(prefs) == original, "Wrong disc committed the selected case");
            ui.pick(FileSelection::resume_disc, 2, {moved});
            ui.require(!game.pending_ && !game.panel_pause_ && game.story_->game.phase == story::Phase::prediction &&
                       last_case(prefs) == trial, "Disc replacement forgot the selected case");
        }
        fs::remove(branch);
        fs::remove(branch.parent_path());
        fs::remove(original);
        fs::remove(recent);
    }

    // Optional native-driver audit. Render both ways at the same playhead.
    // The source artwork must always retain its original layout and hit areas.
    void compare_art(const std::string& name)
    {
        using enum cue::VideoMode;
        if (player.video_filter_.mode()!=original || !player.story_) return;
        const auto buttons = player.story_->buttons;
        const auto shown = player.shown_time_;
        const auto save = [&](const char* suffix) {
            const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
                SDL_RenderReadPixels(player.renderer_.get(), nullptr), SDL_DestroySurface);
            const auto path = (output / (name + suffix + ".bmp")).string();
            require(pixels && SDL_SaveBMP(pixels.get(), path.c_str()), "Could not capture artwork");
        };
        const auto compare_layout = [&] {
            const auto& current = player.story_->buttons;
            require(buttons.size()==current.size() && shown==player.shown_time_, "Neural Restoration moved the scene");
            for (std::size_t i=0; i<buttons.size(); ++i) {
                const auto& a = buttons[i];
                const auto& b = current[i];
                require(a.action==b.action && a.value==b.value && a.area.x==b.area.x && a.area.y==b.area.y &&
                        a.area.w==b.area.w && a.area.h==b.area.h, "Neural Restoration moved a hit area");
            }
        };
        save("-original");
        const auto start = SDL_GetTicksNS();
        player.video_filter_.select(remastered);
        require(player.video_filter_.mode()==remastered, "Neural Restoration unavailable for artwork audit");
        // Save the exact held texture. The story tests use its identity to
        // check that interrupting an audio preview preserves the picture.
        auto held_texture = std::move(player.texture_);
        if (held_texture) player.refresh_video();
        player.render();
        const auto first = SDL_GetTicksNS();
        compare_layout();
        const auto builds = player.artwork_.stats().builds;
        player.render();
        const auto repeat = SDL_GetTicksNS();
        require(builds==player.artwork_.stats().builds, "Stationary screen re-ran artwork filter");
        compare_layout();
        save("-remastered");
        if (name == "menu-view") {
            require(!player.video_filter_.face_unavailable(), "Missing Neural Restoration face model");
            player.video_filter_.select(ai);
            require(player.video_filter_.mode() == ai && !player.video_filter_.face_unavailable(),
                    "Missing Smart Upscale face model");
            player.render();
            save("-smart");
        }
        player.video_filter_.select(original);
        player.texture_ = std::move(held_texture);
        player.render();
        compare_layout();
        const auto& s = player.artwork_.stats();
        std::ofstream log(output / "art.csv", std::ios::app);
        log << name << ',' << (first-start)/1e6 << ',' << (repeat-first)/1e6 << ',' << s.builds << ','
            << s.hits << ',' << s.neural << ',' << s.portraits << ',' << s.fallback << ',' << s.bytes
            << ',' << s.evictions << ',' << s.peak_ms << ',' << buttons.size() << '\n';
        require(s.bytes<=cue::ArtRenderer::budget && s.fallback==0, "Artwork fell back or exceeded budget");
    }

    void inspect(std::string name)
    {
        player.render();
        if (review_art) compare_art(name);
        if (!capture) return;
        const auto path = (output / (name + ".bmp")).string();
        const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
            SDL_RenderReadPixels(player.renderer_.get(), nullptr), SDL_DestroySurface);
        require(pixels && SDL_SaveBMP(pixels.get(), path.c_str()), "Snapshot failed");
    }

    void music(Id expected)
    {
        if (!SDL_WasInit(SDL_INIT_AUDIO)) return;
        const auto current = player.music_ ? player.music_->resource : 0;
        require(current == expected, "Expected music " + std::to_string(expected) + ", got " + std::to_string(current));
    }

    void pointer(SDL_EventType type, float x, float y)
    {
        SDL_Event event{};
        event.type = type;
        float sx, sy;
        require(SDL_RenderCoordinatesToWindow(player.renderer_.get(), x, y, &sx, &sy), "Mouse mapping failed");
        const auto window = SDL_GetWindowID(player.window_.get());
        if (type == SDL_EVENT_MOUSE_MOTION) {
            event.motion.windowID = window;
            event.motion.x = sx;
            event.motion.y = sy;
        } else {
            event.button.windowID = window;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.x = sx;
            event.button.y = sy;
        }
        player.handle(event);
        if (type == SDL_EVENT_MOUSE_BUTTON_UP)
            require(std::abs(event.button.x - x) < 1 && std::abs(event.button.y - y) < 1, "Mouse coordinates did not round trip");
    }

    void click(A action, Id value = 0)
    {
        player.render();
        auto& screen = player.story_.value();
        for (auto b : screen.buttons) {
            if (b.action != action || b.value != value) continue;
            pointer(SDL_EVENT_MOUSE_BUTTON_UP, b.area.x + b.area.w/2, b.area.y + b.area.h/2);
            return;
        }
        throw std::runtime_error("Button unavailable " + std::to_string(int(action)) + "/" + std::to_string(value) +
                                 " [" + player.status_ + "]");
    }

    void target(float x, float y, A action, Id id)
    {
        const auto& screen = *player.story_;
        const auto i = screen.hit(x, y);
        require(i >= 0 && screen.buttons[i].action == action && screen.buttons[i].value == id,
                "Wrong control under pointer " + std::to_string(int(x)) + "/" + std::to_string(int(y)));
    }

    void key(SDL_Keycode key, SDL_Keymod mod = 0)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.key = key;
        event.key.mod = mod;
        player.handle(event);
    }

    // Advance only the test clock, decoding movie frames through the usual queue.
    void finish()
    {
        for (int i = 0; i < 20000 && player.story_playing(); ++i) {
            require(player.playing_, "Stalled scene");
            const auto& s = *player.scene_sequence_;
            const auto& cue = s.cues[s.current];
            if (cue.asset == 5900 || cue.asset == 305 || cue.asset == 252) music(0);
            if (cue.asset == 5657 && cue.step.suspend_music) {
                music(0);
                if (SDL_WasInit(SDL_INIT_AUDIO)) require(s.suspended_music == 1200, "Lost cross-examination theme");
            }
            if (cue.asset == 5657 && cue.step.movie && cue.step.movie->poster == 4034) music(1200);
            player.paused_at_ += 3600;
            if (player.audio_) SDL_ClearAudioStream(player.audio_.get());
            player.playback();
        }
        require(!player.story_playing(), "Scene timed out");
    }

    void choose(Id c, bool decode = false)
    {
        auto& screen = *player.story_;
        const auto old = screen.game.commands.size();
        if (c == story::trial || c == story::rest || c == story::dismiss) {
            const bool immediate = c == story::dismiss && screen.game.no_questions();
            click(c == story::trial ? A::trial : c == story::rest ? A::rest : A::dismiss);
            if (immediate) {
                require(!screen.confirm && player.story_playing() && player.scene_sequence_->cues.front().asset == 344,
                        "No Questions should leave immediately");
            } else {
                click(A::confirm);
            }
        } else {
            if (c >= 2000) {
                const auto t = screen.game.data->questions.at(c).topic;
                if (screen.topic != t) click(A::topic, t);
                if (c == 2003 || c == 2104 || c == 4028) inspect("question-" + std::to_string(c));
            }
            click(A::choose, c);
        }
        if (player.story_playing()) {
            if (decode || capture) finish();
            else key(SDLK_S);
        }
        require(screen.game.commands.size() == old+1 && screen.game.commands.back() == c, "Missed action " + std::to_string(c));
    }

    void route(std::span<const Id> commands)
    {
        for (Id id : commands) choose(id, id == 2104 || id == 4028 || id == 4044);
    }

    void checkpoint()
    {
        const auto copy = player.story_->game;
        key(SDLK_S, SDL_KMOD_CTRL);
        require(player.status_ == "Case saved", "Could not save case");
        key(SDLK_L, SDL_KMOD_CTRL);
        const auto& restored = player.story_->game;
        require(player.status_ == "Case resumed" && restored.score == copy.score && restored.values == copy.values &&
                restored.current == copy.current && restored.commands == copy.commands && restored.phase == copy.phase &&
                restored.ending == copy.ending && restored.active == copy.active && restored.promises == copy.promises &&
                restored.ruby_answers == copy.ruby_answers &&
                restored.directed_acquittal == copy.directed_acquittal &&
                restored.defense_questioned == copy.defense_questioned, "Saved case changed on reload");
    }

    void read_reports()
    {
        const auto save = player.case_file_;
        player.case_file_ = output / "report.save";
        const auto at = [&](int expected) {
            require(player.office_->document && player.office_->document_y == expected,
                    "Expected report offset " + std::to_string(expected));
        };
        require(player.office_->catalog.documents.size() == 11, "Document catalog changed");
        for (Id i = 0; i < 11; ++i) {
            click(A::document, i);
            at(0);
            const auto id = player.office_->document_id;
            if (review_art) inspect("evidence-" + std::to_string(id));
            const int limit = id < 357 ? 0 : id == 359 ? 259 : 285;
            const auto bar = player.document_bar();
            require(bar.limit == limit && bar.track.y == 100 && bar.track.h == 360 &&
                    player.office_->document->w == 618 && player.document_view_height() == 472,
                    "Incorrect report geometry for " + std::to_string(id));
            if (limit) {
                if (id == 357) inspect("report-top");
                pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, 632, 468);
                at(10);
                require(player.office_->scroll_press.has_value(), "Missing scroll press");
                const auto when = player.office_->scroll_press->repeat_at;
                player.poll_document(when - 1);
                at(10);
                player.poll_document(when);
                at(20);
                player.poll_document(when + 50);
                at(30);
                pointer(SDL_EVENT_MOUSE_BUTTON_UP, 632, 468);
                require(!player.office_->scroll_press, "Scroll press outlived release");
                key(SDLK_PAGEDOWN);
                at(limit);
                key(SDLK_UP);
                at(limit / 10 * 10);
                key(SDLK_DOWN);
                at(limit);
                key(SDLK_PAGEUP);
                at(0);
                pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, 632, 108);
                pointer(SDL_EVENT_MOUSE_MOTION, 632, 500);
                at(limit);
                pointer(SDL_EVENT_MOUSE_BUTTON_UP, 632, 500);
                at(limit); // Releasing the drag over Exit must not close the report.
                if (id == 357) {
                    inspect("report-bottom");
                    checkpoint();
                    at(limit);
                }
                key(SDLK_HOME);
                at(0);
                pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, 632, 360);
                at(limit);
                SDL_Event lost{};
                lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                player.handle(lost);
                require(!player.office_->scroll_press, "Lost focus with a held scroll control");
                pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, 632, 92);
                pointer(SDL_EVENT_MOUSE_BUTTON_UP, 632, 92);
                at(limit / 10 * 10);
            }
            key(SDLK_END);
            at(limit);
            player.render();
            require(player.story_->hit(632, 496) >= 0 && player.story_->hit(600, 22) < 0, "Misplaced Exit control");
            click(A::documents);
            require(!player.office_->document && player.office_->shelf == OfficeShelf::documents, "Exit report failed");
        }
        require(player.history_.documents.size() == 11, "Missing report history");
        player.case_file_ = save;
    }

    void other_verdicts()
    {
        using namespace routes;
        for (Id verdict : {5425,5426,5427}) {
            const bool both = verdict == 5427;
            const auto visit = [&](std::span<const Id> interview) {
                route(interview);
                click(A::witnesses);
                finish();
            };
            if (verdict != 5426) visit(ruby_office);
            if (verdict != 5425) visit(yvonne_office);
            if (both) visit(simon_office);
            if (both) route(both_promises);
            else if (verdict == 5425) {
                choose(story::trial);
                click(A::preview, no_promises[1]);
                player.set_playing(false);
                player.paused_at_ = 0.25;
                const auto* line = player.audio_.get();
                click(A::choose, no_promises[1]);
                require(player.story_->next && player.playhead() >= 0.25 && player.audio_.get() == line &&
                        player.scene_sequence_->cues.front().step.narration == 1136,
                        "Choosing the prediction restarted its reading");
                finish();
                route(std::span{no_promises}.subspan(2));
            } else route(no_promises);
            if (verdict != 5426) route(ruby_court);
            if (verdict != 5425) route(yvonne_court);
            if (both) {
                route(simon_court);
                route(looper_court);
            } else {
                choose(story::rest);
                require(player.story_->game.active == 5 && player.story_->topic != 0, "Missing Hayes topic");
                inspect("hayes");
            }
            choose(story::dismiss, true);
            require(player.story_->game.phase == story::Phase::result &&
                    player.story_->game.murder_verdict == verdict, "Wrong alternate verdict");
            click(A::results);
            inspect("ending-" + std::to_string(verdict));
            click(A::new_case);
        }
    }

    void alternate_questions()
    {
        using namespace routes;
        player.case_file_ = output / "alternate.save";
        choose(100);
        click(A::topic, 2001);
        click(A::preview, 2001);
        player.set_playing(false);
        player.paused_at_ = 0.350;
        const auto* spoken = player.audio_.get();
        click(A::choose, 2001);
        require(player.story_->next && !player.story_->previewing && player.playhead() >= 0.350 &&
                player.audio_.get() == spoken && player.scene_sequence_->cutaway_at.has_value(),
                "Choosing a spoken question restarted its audio or lost the cutaway");
        music(1109);
        key(SDLK_ESCAPE);
        require(!player.story_playing() && player.story_->game.commands.back() == 2001,
                "Stopping the answer lost the choice");
        music(1109);
        choose(2002, true);
        music(1109);
        checkpoint();
        music(1109);
        key(SDLK_N, SDL_KMOD_CTRL);
        click(A::confirm);
        route(ruby_office);
        click(A::witnesses);
        finish();
        route(yvonne_alternate);
        route(no_promises);
        choose(240);
        choose(2020, true);
        music(1208);
        checkpoint();
        music(1208);
        route(std::span{ruby_correction}.subspan(2));
        require(player.story_->game.last_reply == 2119 && !player.story_->game.current.at(2001),
                "Ruby's withdrawn topic survived");
        inspect("ruby-correction");
        choose(story::dismiss, true);
        route(yvonne_exception);
        checkpoint();
        choose(story::dismiss, true);
        require(player.story_->game.looper_unlocked(), "Missing fourth witness after alternate report");
        choose(243);
        choose(story::dismiss);
        choose(story::rest, true);
        require(player.story_->game.directed_acquittal, "Unexpected alternate ruling");
        const auto rare = [&](std::span<const Id> inputs, Id question, Id reply) {
            key(SDLK_N, SDL_KMOD_CTRL);
            if (player.story_->confirm) click(A::confirm);
            route(inputs);
            checkpoint();
            choose(question, true);
            require(player.story_->game.last_reply == reply, "Wrong reply after resuming testimony");
            inspect("reply-" + std::to_string(reply));
        };
        rare(ruby_high, 2012, 2015);
        rare(yvonne_high, 2565, 2538);
        rare(simon_low, 3063, 3040);
    }

    void application_menu()
    {
        const auto commands = player.story_->game.commands;
        pointer(SDL_EVENT_MOUSE_MOTION, 42, 20);
        require(player.hovered_tab_ == 0, "File heading does not highlight");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 42, 20);
        pointer(SDL_EVENT_MOUSE_MOTION, 63, 136);
        require(player.menu_ == 0 && player.menu_row_ == 3, "Save case row does not match the pointer");
        inspect("menu-file");
        pointer(SDL_EVENT_MOUSE_MOTION, 157, 18);
        require(player.menu_ == 1 && player.menu_row_ == -1, "Could not slide to Playback");
        pointer(SDL_EVENT_MOUSE_MOTION, 304, 20);
        require(player.menu_ == 2, "Could not slide to View");
        inspect("menu-view");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 57, 422);
        require(player.menu_ == -1 && !player.story_playing() && player.story_->game.commands == commands,
                "Clicking outside a menu selected the witness underneath it");

        key(SDLK_F, SDL_KMOD_ALT);
        key(SDLK_UP);
        require(player.menu_ == 0 && player.menu_row_ == 6, "Menu did not wrap to Quit");
        key(SDLK_DOWN);
        require(player.menu_row_ == 0, "Menu did not wrap to Open discs");
        key(SDLK_LEFT);
        require(player.menu_ == 2 && player.menu_row_ == 0, "Left from File did not select View");
        key(SDLK_RIGHT);
        require(player.menu_ == 0, "Right from View did not select File");
        key(SDLK_ESCAPE);
        require(player.menu_ == -1 && player.story_->topic == 0, "Esc did not dismiss the menu");
        key(SDLK_V, SDL_KMOD_ALT);
        key(SDLK_DOWN);
        key(SDLK_DOWN);
        key(SDLK_RETURN);
        require(player.menu_ == -1 && player.story_->confirm == A::trial, "Keyboard View / Courtroom");
        click(A::cancel);
        key(SDLK_F, SDL_KMOD_ALT);
        SDL_Event lost{};
        lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
        player.handle(lost);
        require(player.menu_ == -1 && player.hovered_tab_ == -1 && player.menu_row_ == -1,
                "Menu stayed active after losing focus");
        player.render(); // Rebuild office hit boxes after cancelling the trial prompt.
    }

    void check_street_scene()
    {
        require(player.movie_kind_ == cue::MovieKind::travel, "Street movie missed the travel filter");
        // 140.MOV fades in from black. Frame 76 has a lit picture in all four corners.
        do {
            if (player.audio_) SDL_ClearAudioStream(player.audio_.get());
            player.fill();
            player.present_frames(5.1);
        } while (!player.end_ && player.frames_.empty());
        const auto timestamp = player.shown_time_;
        const auto running = player.playing_;
        player.set_playing(false);
        const auto paused = player.playhead();
        key(SDLK_V, SDL_KMOD_ALT);
        key(SDLK_END);
        key(SDLK_UP);
        key(SDLK_UP);
        key(SDLK_RETURN);
        require(player.video_filter_.mode() == cue::VideoMode::soft &&
                player.texture_->w == 512 && player.texture_->h == 384, "Soft did not refresh paused frame");
        inspect("ruby-street-soft");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 310, 20);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 310, menu_height + menu_padding + 4.5f*menu_row_height);
        require(player.video_filter_.mode() == cue::VideoMode::original && player.texture_->w == 256 &&
                player.texture_->h == 192 && player.shown_time_ == timestamp && player.playhead() == paused &&
                !player.playing_, "Original did not restore the same paused frame");
        player.set_playing(running);
        inspect("ruby-street");
        auto* renderer = player.renderer_.get();
        SDL_FRect view;
        require(SDL_GetRenderLogicalPresentationRect(renderer, &view), "Missing game viewport");
        const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
            SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
        require(pixels != nullptr, "Could not read the street scene");
        const float top = view.y + view.h * menu_height / canvas_height;
        for (float y : {top + 2, view.y + view.h - 3}) {
            for (float x : {view.x + 2, view.x + view.w - 3}) {
                Uint8 r, g, b, a;
                require(SDL_ReadSurfacePixel(pixels.get(), int(x), int(y), &r, &g, &b, &a) && (r || g || b),
                        "Street scene does not fill the playfield");
            }
        }
    }

    void final_frame()
    {
        player.open_movie("MOVIES1/CLOSNEWS/410B.MOV");
        player.set_playing(false);
        while (!player.end_) {
            if (player.audio_) SDL_ClearAudioStream(player.audio_.get());
            player.fill();
            player.present_frames(100);
        }
        if (player.audio_) SDL_ClearAudioStream(player.audio_.get());
        player.paused_at_ = 17439.0 / 600;
        require(std::abs(player.shown_time_ - 16880.0 / 600) < 1e-6 && !player.movie_finished(),
                "The last picture must remain visible after the audio queue drains");
        player.paused_at_ = 17440.0 / 600;
        require(player.movie_finished(), "Movie held past the QuickTime duration");
        player.clear_movie();
    }

    void play()
    {
        using namespace routes;
        require(player.story_playing(), "Missing startup");
        if (review_art) {
            require(SDL_SetWindowSize(player.window_.get(), 1280, 1040), "Review window resize failed");
            std::ofstream(output / "art.csv") << "scene,first_ms,repeat_ms,builds,hits,neural,portraits,fallback,bytes,evictions,peak_ms,buttons\n";
        }
        key(SDLK_P, SDL_KMOD_ALT);
        inspect("menu-playback");
        key(SDLK_RETURN);
        require(player.menu_ == -1 && player.story_playing(), "Playback menu stopped the scene");
        require(!player.playing_, "Pause");
        key(SDLK_SPACE);
        require(player.playing_, "Resume");
        finish();
        require(player.title_, "Missing title");
        inspect("title");
        music(1304);
        player.poll_title(player.title_deadline_-1);
        require(!player.story_playing(), "Idle introduction started early");
        player.poll_title(player.title_deadline_);
        require(player.reel_mode_ == ReelMode::attract && player.scene_sequence_->cues.back().asset == 60,
                "Idle introduction should stop before entering the office");
        music(1100);
        finish();
        require(player.title_ && player.story_->game.commands.empty(), "Idle loop started a case");
        player.poll_title(player.title_deadline_);
        click(A::skip);
        require(player.title_, "Skipping the idle loop should restore the title");
        music(1304);
        click(A::intro);
        require(player.story_playing(), "Missing intro");
        finish();
        inspect("office");
        application_menu();
        target(57, 422, A::choose, story::visit);
        target(57, 447, A::choose, story::visit+2);
        require(player.story_->hit(170, 422) < 0, "Empty space beside a witness is clickable");
        music(1103);
        click(A::documents);
        inspect("documents");
        click(A::document);
        music(1103);
        require(player.office_->document && player.history_.documents.size() == 1, "Open document");
        inspect("document");
        click(A::documents);
        read_reports();
        click(A::tapes);
        for (Id i = 0; i < player.office_->catalog.tapes.size(); ++i) {
            click(A::collection, i);
            music(0);
            require(player.story_layers_.size() == 2, "Missing tape still");
            inspect("tapes-" + std::to_string(i));
            if (player.office_->collections().at(i).id == 502) {
                require(std::ranges::count(player.story_->buttons, A::tape, &story::Button::action) == 6,
                        "Split a multi-part tape into menu entries");
                click(A::tape);
                require(player.movie_path_.ends_with("YTP_1A.MOV") && player.tapes_left_.size() == 2 &&
                        player.tapes_left_.front().ends_with("YTP_1B.MOV") &&
                        player.tapes_left_.back().ends_with("YTP_1C.MOV"), "Lost a tape part");
                for (int j = 0; j < 20000 && player.playing_; ++j) {
                    player.paused_at_ += 3600;
                    if (player.audio_) SDL_ClearAudioStream(player.audio_.get());
                    player.playback();
                }
                require(!player.playing_ && player.history_.recordings.size() == 3 &&
                        player.movie_path_.ends_with("YTP_1C.MOV"), "Wrong tape stopping point");
                require(!player.active_tape(), "Finished tape still selected");
                inspect("tape-finished");
                checkpoint();
                require(player.history_.recordings.size() == 3 && player.story_layers_.size() == 2,
                        "Restoring a multi-part tape lost a recording");
            }
            click(A::tapes);
        }
        click(A::collection);
        click(A::play_all);
        require(player.movie_ && player.background_ && !player.tapes_left_.empty(), "Tape playlist");
        player.paused_at_ += 0.3;
        player.playback();
        inspect("tape");
        target(540, 499, A::play_all, 0);
        target(23, 422, A::tape, 0);
        require(player.story_->hit(209, 422) < 0, "Clip extends past its text");
        const auto pending_tapes = player.tapes_left_;
        key(SDLK_G);
        require(player.story_->confirm == A::trial && !player.playing_, "Trial prompt left the tape running");
        key(SDLK_ESCAPE);
        require(player.playing_ && player.tapes_left_ == pending_tapes, "Cancelling lost tape playback");
        key(SDLK_SPACE);
        click(A::trial);
        click(A::cancel);
        require(!player.playing_, "Cancelling restarted a paused tape");
        key(SDLK_ESCAPE);
        require(!player.movie_ && player.tapes_left_.empty() && player.office_->collection == 0 &&
                player.story_layers_.size() == 2, "Escape left the tape collection");
        click(A::play_all);
        click(A::tape, 1);
        require(player.active_tape() && player.tapes_left_.empty(), "Reselecting a clip left Play All queued");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 320, 156);
        require(!player.movie_ && player.office_->collection == 0 && player.tapes_left_.empty() &&
                player.history_.recordings.size() == 3, "Tape interruption advanced the playlist or marked a recording complete");
        click(A::play_all);
        click(A::witnesses);
        click(A::trial);
        inspect("trial-confirm");
        click(A::cancel);
        require(!player.story_->confirm && !player.movie_ && player.tapes_left_.empty(), "Back to the office");
        click(A::choose, 100);
        require(player.texture_ && player.scene_sequence_->cues.front().asset == 140, "Missing first frame on entry");
        check_street_scene();
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 320, 158);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 100,
                "Click on the picture skipped the witness appearance");
        finish();
        music(1108);
        require(player.movie_kind_ == cue::MovieKind::standard, "Street filter leaked into Ruby's interview");
        inspect("ruby");
        click(A::topic, 2001);
        const auto* held = player.texture_.get();
        require(held != nullptr, "Missing interview frame");
        player.render();
        target(43, 425, A::topic, 2002);
        target(43, 453, A::topic, 2001);
        target(43, 481, A::topic, 2003);
        target(261, 425, A::preview, 2003);
        target(290, 428, A::choose, 2003);
        require(player.story_->hit(600, 430) < 0 && player.story_->hit(288, 434) < 0,
                "Blank space should not ask a question");
        click(A::preview, 2003);
        inspect("question-preview");
        target(261, 453, A::preview, 2001);
        click(A::preview, 2001);
        require(player.story_->previewing == 2001 && player.story_->heard.empty() &&
                player.texture_.get() == held, "Interrupted question preview lost the picture or counted as heard");
        click(A::skip);
        require(player.texture_.get() == held, "Skipping audio lost the interview frame");
        key(SDLK_S, SDL_KMOD_CTRL);
        const auto ruby_before = checkpoint::load(player.case_save_path());
        click(A::choose, 2003);
        require(player.scene_sequence_->cues.front().step.narration == 1002, "Skipped preview suppressed the question");
        player.set_playing(false);
        player.paused_at_ = 0.776;
        player.playback();
        require(player.texture_.get() == held && player.scene_sequence_->cutaway_at == 0.777, "Early cutaway");
        player.paused_at_ = 0.777;
        player.playback();
        require(!player.texture_ && player.story_layers_.size() == 2 && !player.scene_sequence_->cutaway_at &&
                player.scene_sequence_->current == 0 && player.story_->game.commands.size() == 1, "Cutaway ended prompt");
        const auto pose = player.story_layers_.back().position;
        require(pose.x == 80 && pose.y == 88 && pose.w == 280 && pose.h == 236, "Unexpected response pose");
        inspect("question-cutaway");
        player.set_playing(true);
        key(SDLK_ESCAPE);
        require(!player.story_playing() && player.story_->game.commands.size() == 2 &&
                player.story_->game.commands.back() == 2003, "Stopping a prompt undid the choice");
        const auto interrupted = player.story_->game;
        key(SDLK_L, SDL_KMOD_CTRL);
        click(A::preview, 2003);
        finish();
        require(player.story_->game.commands.size() == 1, "Preview should not ask a question");
        click(A::choose, 2003);
        require(player.story_->next && player.scene_sequence_->cues.front().asset == 2004, "Completed question preview repeated");
        key(SDLK_S, SDL_KMOD_CTRL);
        require(checkpoint::load(player.case_save_path()).play->commands == interrupted.commands,
                "Saving mid-answer lost the choice");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 320, 154);
        require(!player.story_->next && player.story_->game.values == interrupted.values &&
                player.story_->game.score == interrupted.score && player.story_->game.current == interrupted.current,
                "Interrupting the reply changed the outcome");
        key(SDLK_L, SDL_KMOD_CTRL);
        require(player.story_->game.commands == interrupted.commands && player.story_->game.current == interrupted.current,
                "Resuming a mid-answer save did not continue with the next questions");
        checkpoint::save(player.case_save_path(), ruby_before);
        key(SDLK_L, SDL_KMOD_CTRL);
        choose(2003, true);
        require(player.story_->game.current == interrupted.current && player.story_->game.values == interrupted.values &&
                player.story_->game.score == interrupted.score && player.story_->game.last_reply == interrupted.last_reply,
                "Finishing an answer produced a different outcome from skipping");
        inspect("answer");
        const auto* reply = player.texture_.get();
        click(A::preview, 2004);
        finish();
        require(reply && player.texture_.get() == reply, "Preview replaced the reply with a different image");
        inspect("after-preview");
        checkpoint();
        require(player.story_->topic == 2001, "Restore topic");
        inspect("restored");
        route(std::span{ruby_office}.subspan(2));
        click(A::witnesses);
        finish();
        route(yvonne_office);
        click(A::witnesses);
        finish();
        choose(story::trial, true);
        require(player.media_.size() == 2, "Did not find matching Disc 2");
        inspect("prediction");
        music(1102);
        for (Id i = 0; i < 4; ++i) {
            click(A::preview, story::predict+i);
            require(player.scene_sequence_->cues.front().step.narration == 1133+i, "Unexpected prediction line");
            finish();
        }
        click(A::choose, story::predict);
        require(player.scene_sequence_->cues.front().asset == 279, "Prediction repeated after preview");
        finish();
        inspect("opening");
        music(1300);
        choose(231);
        checkpoint();
        inspect("opening-half");
        require(std::ranges::none_of(player.story_->buttons, [](const auto& b) {
            return b.value == story::submit_opening;
        }), "Done enabled before choosing both motives");
        choose(220);
        choose(232);
        choose(222);
        inspect("opening-ready");
        choose(story::submit_opening, true);
        inspect("call");
        music(1201);
        key(SDLK_M);
        require(player.browsing_, "Missing movie browser");
        key(SDLK_F2);
        require(player.story_visible() && player.story_layers_.size() == 2, "Could not return to witness selection");
        music(1201);
        inspect("call-restored");
        route(ruby_court);
        route(yvonne_court);
        inspect("looper");
        choose(243);
        require(player.story_->topic == 3501, "Looper did not open his topic");
        inspect("looper-active");
        route(std::span{looper_court}.subspan(1));
        choose(story::rest, true);
        inspect("james");
        music(1210);
        checkpoint();
        inspect("james-restored");
        choose(4028, true);
        checkpoint();
        inspect("after-defense-question");
        key(SDLK_C);
        require(player.story_->confirm == A::dismiss, "No confirmation after asking James a question");
        inspect("dismiss-confirm");
        click(A::cancel);
        const auto last_topic = player.story_->game.data->questions.at(4044).topic;
        if (player.story_->topic != last_topic) click(A::topic, last_topic);
        click(A::choose, 4044);
        key(SDLK_ESCAPE);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 345,
                "Interrupting the second confrontation lost James's confession");
        key(SDLK_RETURN);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 306,
                "Interrupting the confession skipped the courtroom response");
        key(SDLK_S);
        const auto interrupted_ending = player.story_->game;
        key(SDLK_L, SDL_KMOD_CTRL);
        require(player.story_->game.commands.back() == 4028, "Could not restore the first confrontation");
        choose(4044, true);
        require(player.story_->game.murder_verdict == 5428 && player.story_->game.score == 98, "Wrong verdict");
        require(player.story_->game.score == interrupted_ending.score &&
                player.story_->game.murder_verdict == interrupted_ending.murder_verdict &&
                player.story_->game.theft_verdict == interrupted_ending.theft_verdict &&
                player.story_->game.commands == interrupted_ending.commands,
                "The confrontation outcome depended on playing through the movies");
        require(player.title_, "Closing news should return to the end title");
        music(1304);
        inspect("end-title");
        click(A::results);
        inspect("verdict");
        checkpoint();
        key(SDLK_ESCAPE);
        click(A::replay);
        require(player.story_playing(), "Replay did not start");
        click(A::skip);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 450,
                "Interrupting the confession skipped the jury verdict");
        key(SDLK_S);
        click(A::credits);
        inspect("credits");
        require(player.scene_sequence_->cues.size() == 6 &&
                std::ranges::all_of(player.scene_sequence_->cues, [](const auto& cue) {
                    return cue.step.wait == mohawk::SceneWait::timer && cue.step.milliseconds == 10000;
                }), "Credits timing");
        finish();
        click(A::new_case);
        require(player.story_->game.score == 10 && player.story_->game.commands.empty(), "New case retained history");
        route(no_promises);
        choose(240);
        choose(story::dismiss);
        choose(story::rest, true);
        require(player.story_->game.directed_acquittal && player.story_->game.phase == story::Phase::result,
                "The judge should have ended the trial");
        const auto verdict_path = player.case_save_path();
        player.case_file_ = output / "directed.save";
        checkpoint();
        player.case_file_ = verdict_path;
        inspect("directed");
        music(0);
        click(A::replay);
        require(player.scene_sequence_->cues.front().asset == 310, "Missing directed verdict replay");
        key(SDLK_RETURN);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 311,
                "Interrupting the ruling did not reach the next asset");
        finish();
        click(A::new_case);
        require(player.story_->game.phase == story::Phase::office, "New case did not return to the office");
        key(SDLK_N, SDL_KMOD_CTRL);
        click(A::cancel);
        key(SDLK_N, SDL_KMOD_CTRL);
        click(A::confirm);
        require(player.story_->game.commands.empty(), "Could not restart from File menu");
        auto broken = checkpoint::load(player.case_save_path());
        const auto intact_path = player.case_save_path();
        player.case_file_ = output / "invalid.save";
        broken.play->commands.insert(broken.play->commands.begin(), 4044);
        checkpoint::save(player.case_file_, broken);
        bool rejected = false;
        try { player.resume_case(); } catch (const std::exception&) { rejected = true; }
        require(rejected && player.story_->game.commands.empty(), "Accepted impossible save or lost live case");
        player.case_file_ = intact_path;
        other_verdicts();
        alternate_questions();
        final_frame();
        key(SDLK_T, SDL_KMOD_CTRL);
        require(player.browsing_ && player.browsing_tapes_, "Ctrl+T did not open the tape browser");
        if (review_art) {
            const auto& stats = player.artwork_.stats();
            if (!stats.neural || !stats.portraits || !stats.hits) throw std::runtime_error("Missing art coverage");
        }
    }
};
} // namespace

int main(int argc, char** argv) try {
    if (argc < 3) throw std::runtime_error("Expected a disc and a scratch directory");
    const std::span args{argv + 3, static_cast<std::size_t>(argc-3)};
    const auto enabled = [&](std::string_view flag) {
        return std::ranges::any_of(args, [flag](const char* arg) { return flag == arg; });
    };
    const bool smart = argc >= 6 && std::string_view(argv[3]) == "--benchmark-smart";
    const bool scenes = argc >= 6 && std::string_view(argv[3]) == "--benchmark-scenes";
    const bool benchmark = scenes || smart || (argc >= 6 && std::string_view(argv[3]) == "--benchmark-remastered");
    Sdl init(benchmark || enabled("--audio"));
    const fs::path output(argv[2]);
    fs::create_directories(output);
    if (std::string_view(argv[1]) == "--test-view") {
        StoryDriver::check_view_settings(output);
        return 0;
    }
    if (std::string_view(argv[1]) == "--test-formats") {
        StoryDriver::check_disc_formats(output, arguments(argc - 2, argv + 2));
        return 0;
    }
    if (argc == 5 && enabled("--test-discs")) {
        StoryDriver::check_disc_paths(output, argv[1], argv[4]);
        return 0;
    }
    Launch launch;
    launch.case_file = output / "verdict.save";
    if (benchmark) {
        launch.video = smart ? cue::VideoMode::ai : cue::VideoMode::remastered;
        launch.hidden = true;
        Player session(launch, {});
        session.open_discs(std::array{fs::path(argv[1]), fs::path(argv[4])}, OpenMode::preview);
        StoryDriver{session, output, false}.benchmark(std::span{argv+5, std::size_t(argc-5)},scenes);
        return 0;
    }
    launch.video = cue::VideoMode::original;
    launch.hidden = enabled("--review-art");
    Player player(launch, {});
    player.open_discs(std::array{fs::path(argv[1])});
    StoryDriver{player, output, enabled("--capture"), launch.hidden}.play();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
