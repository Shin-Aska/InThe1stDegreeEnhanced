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
    std::map<std::string, unsigned> visits;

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

    static void check_wide_geometry()
    {
        // Cover every logical width, including both sides of each Adaptive breakpoint.
        for (int width=675; width<=1290; ++width) {
            story::WideLayout layout;
            layout.arrange(width,640,320,false);
            const auto file = layout.file;
            const float available = layout.horizontal ? layout.width : file.x;
            const auto scene = [&](float w, float h, bool full_height, bool document = false) {
                layout.arrange(width,w,h,full_height,document);
                if (!SDL_RectsEqualFloat(&file,&layout.file))
                    throw std::runtime_error("Scene moved navigation at canvas width "+std::to_string(width));
                const auto& p = layout.picture;
                const float page_width = p.w + (document ? 20 : 0);
                if (p.x<-.01f || std::abs(2*p.x+page_width-available)>.01f ||
                    std::abs(p.w/p.h-w/h)>.001f || p.y<layout.top-.01f ||
                    p.y+p.h>(layout.horizontal ? file.y : layout.bottom)+.01f)
                    throw std::runtime_error("Scene was stretched or incorrectly centered");
            };
            scene(456,196,true);       // Title
            scene(640,480,true);       // Travel
            scene(632,320,false);      // Tape
            scene(648,320,false);      // Courtroom
            scene(618,472,true,true);  // Report with scrollbar
            scene(640,320,false);      // Return to the interview
        }
    }

    static void check_view_settings(const fs::path& directory)
    {
        using enum cue::VideoMode;
        check_wide_geometry();
        const storage::SaveStage scratch(directory / "view-test");
        const auto file = scratch.directory / "save";
        {
            Player first({}, file);
            StoryDriver ui{first, directory, false};
            ui.require(first.settings_.video == ai &&
                       first.video_filter_.mode() == soft && first.video_filter_.ai_unavailable(),
                       "First launch should request Smart Upscale and fall back on the dummy driver");
            ui.require(!fs::exists(file), "Fallback changed the preference on disk");
            ui.require(std::size(view_items) == 5 && view_items[0].action == Action::office &&
                       view_items[1].action == Action::interviews && view_items[2].action == Action::courtroom &&
                       view_items[3].action == Action::achievements && view_items[4].action == Action::shortcuts,
                       "Missing View commands");
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_END);
            ui.require(first.menu_ == 2 && first.menu_row_ == 4 &&
                       first.menu_item(310, menu_height + menu_padding + 4.5f*menu_row_height) == 4,
                       "View did not end at Keyboard shortcuts");
            dialog_keys({SDLK_F5, SDLK_ESCAPE});
            ui.key(SDLK_RETURN);
            ui.require(!first.panel_pause_ && first.menu_ < 0 && !SDL_HasEvent(SDL_EVENT_KEY_DOWN) &&
                       first.settings_.video == ai && !fs::exists(file),
                       "Shortcut guide did not consume input without a disc");
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_END);
            ui.key(SDLK_UP);
            ui.key(SDLK_RETURN);
            first.render();
            ui.require(first.achievement_panel_.has_value() && first.menu_ < 0 && !first.pending_,
                       "Achievements should open without discs");
            ui.key(SDLK_ESCAPE);
            ui.require(!first.achievement_panel_ && !fs::exists(file), "Achievements wrote settings or failed to close");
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
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_END);
            ui.key(SDLK_DOWN);
            ui.require(first.menu_row_ == 0, "View did not wrap to Office");
            // F10 should dismiss the menu and open the in-game overlay.
            // Both neural modes fall back to Soft with the dummy driver.
            restoration_keys({SDLK_RIGHT, SDLK_RETURN});
            ui.key(SDLK_F10);
            ui.require(first.menu_ == -1 && fs::exists(file) && cue::ViewSettings::load(file).video == ai,
                       "Could not select Smart Upscale in Settings");
            restoration_keys({SDLK_RIGHT, SDLK_RIGHT, SDLK_RETURN});
            ui.key(SDLK_F10);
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
            // Explicitly select Soft even though it is already the fallback.
            restoration_keys({SDLK_LEFT, SDLK_RIGHT, SDLK_RETURN});
            ui.key(SDLK_F10);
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
            restoration_keys({SDLK_LEFT, SDLK_RETURN});
            ui.key(SDLK_F10);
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
            ui.key(SDLK_F8, SDL_KMOD_CTRL);
            ui.require(restored.video_filter_.mode() == original, "Modified function key changed the filter");
            ui.key(SDLK_F7);
            ui.require(restored.video_filter_.mode() == soft && restored.video_filter_.ai_unavailable() &&
                       cue::ViewSettings::load(file).video == ai && restored.filter_notice_.find("Soft") != std::string::npos,
                       "F7 lost the requested filter or failed to report the fallback");
            ui.require(!restored.filter_notice_until_, "The filter notice started before the first frame");
            restored.render();
            ui.require(restored.filter_notice_until_ > SDL_GetTicks(), "Missing filter notice");
            restored.filter_notice_until_ = SDL_GetTicks();
            restored.render();
            ui.require(restored.filter_notice_.empty(), "Filter notice did not clear");
            ui.key(SDLK_F6);
            ui.require(cue::ViewSettings::load(file).video == soft, "F6 did not persist Soft after a fallback");
            ui.key(SDLK_F8);
            ui.require(restored.video_filter_.mode() == soft && restored.video_filter_.remastered_unavailable() &&
                       cue::ViewSettings::load(file).video == remastered, "F8 did not request Neural Restoration");
            ui.key(SDLK_V, SDL_KMOD_ALT);
            ui.key(SDLK_F5, SDL_KMOD_NUM);
            ui.require(restored.menu_ == -1 && restored.video_filter_.mode() == original &&
                       cue::ViewSettings::load(file).video == original, "F5 did not switch back to Original");
            dialog_keys({SDLK_F6, SDLK_ESCAPE});
            ui.key(SDLK_F10);
            ui.require(restored.video_filter_.mode() == original && cue::ViewSettings::load(file).video == original,
                       "Cancel did not discard a filter shortcut in Settings");
            dialog_keys({SDLK_F6, SDLK_RETURN});
            ui.key(SDLK_F10);
            ui.require(restored.video_filter_.mode() == soft && cue::ViewSettings::load(file).video == soft,
                       "Settings did not apply the filter shortcut");
        }
        std::ofstream(file) << "layout=unknown\nvideo=unknown\ngpu=bad id\ndenoise=invalid\nface_detail=invalid\nunknown=ignored\n";
        const auto defaults = cue::ViewSettings::load(file);
        if (defaults.layout != cue::Layout::classic || defaults.video != ai || defaults.display != cue::DisplayMode::windowed || !defaults.gpu.empty())
            throw std::runtime_error("Bad preferences did not recover the defaults");
        std::ofstream(file) << "fullscreen=on\n";
        if (cue::ViewSettings::load(file).display != cue::DisplayMode::borderless)
            throw std::runtime_error("Old fullscreen preference lost");
        std::ofstream(file) << "display=fullscreen\nmonitor=missing#1\n";
        const auto exclusive = cue::ViewSettings::load(file);
        if (!exclusive.save(file) || cue::ViewSettings::load(file).display != cue::DisplayMode::fullscreen ||
            cue::ViewSettings::load(file).monitor != "missing#1")
            throw std::runtime_error("Display preferences did not round trip");
        check_graphics_settings(directory, file);
        const storage::SaveStage progress(directory / "progress-test");
        const auto awards = progress.directory / "save";
        std::ofstream(awards, std::ios::binary) << "verdict=1\r\nunknown=1\nfirst_degree=0\n";
        cue::AchievementLog log(awards);
        using enum story::Achievement;
        if (log.earned() != story::Achievements{verdict} || !log.record({verdict}).empty() ||
            log.record({verdict,called_it,first_degree}) != story::Achievements{called_it,first_degree} || log.unsaved() ||
            cue::AchievementLog(awards).earned() != story::Achievements{verdict,called_it,first_degree})
            throw std::runtime_error("Achievement merge, persistence or duplicate suppression failed");
        if (log.record({verdict,first_degree,score_75,score_100}) != story::Achievements{score_75,score_100} ||
            cue::AchievementLog(awards).earned() != story::Achievements{verdict,called_it,first_degree,score_75,score_100})
            throw std::runtime_error("Adding score milestones lost previous unlocks");
        cue::AchievementLog blocked(progress.directory / "missing" / "achievements.ini");
        blocked.record({three_sides});
        if (!blocked.unsaved() || !blocked.earned().contains(three_sides))
            throw std::runtime_error("Write failure lost the session's achievements");
    }

    static void dialog_keys(std::initializer_list<SDL_Keycode> keys)
    {
        for (auto k : keys) {
            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.key = k;
            if (!SDL_PushEvent(&event)) throw std::runtime_error(SDL_GetError());
        }
    }

    static void restoration_keys(std::initializer_list<SDL_Keycode> keys, bool forget = false)
    {
        dialog_keys({SDLK_TAB});
        if (forget) dialog_keys({SDLK_SPACE});
#ifdef _WIN32
        dialog_keys({SDLK_TAB}); // Windows graphics settings
#endif
        dialog_keys({SDLK_TAB});
        dialog_keys(keys);
    }

    // Only the startup picker creates a window. Click it at its actual scale.
    static bool SDLCALL click_settings(void*, SDL_Event* event)
    {
        if (event->type != SDL_EVENT_WINDOW_SHOWN) return true;
        auto* renderer = SDL_GetRenderer(SDL_GetWindowFromEvent(event));
        int height = 0;
        if (SDL_GetRenderLogicalPresentation(renderer, nullptr, &height, nullptr)) {
            const auto click = [&](float x, float y) {
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.windowID = event->window.windowID;
                e.button.button = SDL_BUTTON_LEFT;
                if (SDL_RenderCoordinatesToWindow(renderer, x, y, &e.button.x, &e.button.y)) SDL_PushEvent(&e);
            };
            click(100, 235);          // First hardware row
            click(561, 164);          // Remember
            click(500, height - 224); // Filter
            click(500, height - 107); // Neural Restoration
            click(500, height - 180); // Video mode
            click(500, height - 241); // Borderless (menu opens upward)
            click(510, height - 31);  // Start game
        }
        SDL_Event escape{};
        escape.type = SDL_EVENT_KEY_DOWN;
        escape.key.key = SDLK_ESCAPE;
        SDL_PushEvent(&escape); // Close the dialog if the last click missed.
        return true;
    }

    static void check_graphics_settings(const fs::path& directory, const fs::path& file)
    {
        Launch options;
        const std::string integrated = "gpu-pci-0000_00_02_0-inteluhdgraphics770";
        const std::string discrete = "gpu-nvidia-nvidiageforcertx4060";
        options.devices = {{integrated, "Intel UHD Graphics 770"}, {discrete, "NVIDIA GeForce RTX 4060",true}};
        auto& cards = options.devices;
        const auto first = cue::choose_gpu(cards, "");
        const auto missing = cue::choose_gpu(cards, "gpu-gone");
        if (!first.prompt || first.index != 2 || !missing.prompt || !missing.missing || missing.index ||
            cue::choose_gpu(cards, "auto").prompt || cue::choose_gpu({}, "").prompt ||
            cue::choose_gpu(std::span(cards).first(1), "").prompt)
            throw std::runtime_error("Invalid graphics setup policy");
        if (!cue::gpu_mismatch(cards[1], "Mesa Intel(R) UHD Graphics 770") ||
            cue::gpu_mismatch(cards[1], "NVIDIA GeForce RTX 4060/PCIe/SSE2") ||
            cue::gpu_mismatch(cards[0], "Mesa Intel(R) UHD Graphics 770 (ADL-S GT1)"))
            throw std::runtime_error("Active GPU identification failed");

        cue::SettingsDraft draft{};
        dialog_keys({SDLK_RETURN});
        if (cue::settings_window(nullptr, cards, draft) != cue::DialogResult::apply ||
            draft.values.gpu != discrete || !draft.remember || !draft.values.save(file))
            throw std::runtime_error("First-run GPU choice was lost");
        std::swap(cards[0], cards[1]);
        auto saved = cue::ViewSettings::load(file);
        auto restored = cue::choose_gpu(cards, saved.gpu);
        if (restored.prompt || restored.index != 1)
            throw std::runtime_error("GPU preference depended on enumeration order");
        options.gpu = saved.gpu;
        options.video = cue::VideoMode::original;
        Player player(options, file);
        StoryDriver ui{player, directory, false};
        dialog_keys({SDLK_DOWN, SDLK_ESCAPE});
        ui.key(SDLK_F10);
        ui.require(cue::ViewSettings::load(file).gpu == discrete, "Cancel changed the GPU preference");
        dialog_keys({SDLK_DOWN, SDLK_RETURN});
        ui.pointer(SDL_EVENT_MOUSE_BUTTON_UP, settings_button.x + 12, 19);
        saved = cue::ViewSettings::load(file);
        ui.require(saved.gpu == integrated && saved.video == cue::VideoMode::ai && player.active_gpu_ == discrete,
                   "GPU change switched the active device or lost the saved video mode");
        restoration_keys({SDLK_RIGHT, SDLK_RETURN});
        ui.key(SDLK_F10);
        saved = cue::ViewSettings::load(file);
        ui.require(saved.video == cue::VideoMode::soft && saved.gpu == integrated,
                   "Changing video lost the GPU preference");
        restoration_keys({SDLK_LEFT, SDLK_TAB, SDLK_SPACE, SDLK_DOWN, SDLK_RETURN,
                          SDLK_TAB, SDLK_SPACE, SDLK_END, SDLK_RETURN, SDLK_RETURN}, true);
        ui.key(SDLK_F10);
        saved = cue::ViewSettings::load(file);
        ui.require(saved.gpu.empty() && saved.video == cue::VideoMode::original &&
                   saved.display == cue::DisplayMode::borderless && !saved.monitor.empty() &&
                   player.video_filter_.mode() == cue::VideoMode::original,
                   "Settings did not apply video, fullscreen or ask again");

        const auto fullscreen_id = SDL_GetWindowID(player.window_.get());
        bool extra_window = false;
        const SDL_EventFilter watch = [](void* data, SDL_Event* e) {
            if (e->type == SDL_EVENT_WINDOW_SHOWN) *static_cast<bool*>(data) = true;
            return true;
        };
        ui.require(SDL_AddEventWatch(watch, &extra_window), "Could not watch fullscreen settings");
        // Escape dismisses the dropdown before cancelling the whole overlay.
        restoration_keys({SDLK_TAB, SDLK_SPACE, SDLK_END, SDLK_ESCAPE, SDLK_ESCAPE});
        ui.key(SDLK_F10);
        ui.require(fullscreen_id == SDL_GetWindowID(player.window_.get()) &&
                   cue::window_mode(player.window_.get()) == cue::DisplayMode::borderless &&
                   cue::ViewSettings::load(file).monitor == saved.monitor,
                   "Closing the overlay changed the fullscreen window or monitor");
        // The panel is centered in the 800x520 browser canvas. Exercise the
        // upward-opening list with real fullscreen window coordinates.
        const auto click = [&](float x, float y) {
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = fullscreen_id;
            e.button.button = SDL_BUTTON_LEFT;
            ui.require(SDL_RenderCoordinatesToWindow(player.renderer_.get(), x, y, &e.button.x, &e.button.y)
                       && SDL_PushEvent(&e), "Could not click the fullscreen panel");
        };
#ifdef _WIN32
        constexpr float offset = 16; // Extra row for Windows Graphics Settings
#else
        constexpr float offset = 0;
#endif
        click(500, 296+offset); // Video mode
        click(500, 209+offset); // Windowed
        click(550, 447+offset); // Save changes
        dialog_keys({SDLK_ESCAPE}); // Avoid waiting if a hit area regresses.
        ui.key(SDLK_F10);
        SDL_RemoveEventWatch(watch, &extra_window);
        SDL_FlushEvent(SDL_EVENT_KEY_DOWN);
        ui.require(!extra_window && cue::window_mode(player.window_.get()) == cue::DisplayMode::windowed &&
                   cue::ViewSettings::load(file).monitor == saved.monitor,
                   "In-game dropdown opened a separate window or missed the pointer");
        ui.key(SDLK_F11);
        ui.require(cue::window_mode(player.window_.get()) == cue::DisplayMode::borderless,
                   "F11 did not return to the last fullscreen style");
        ui.key(SDLK_F11);
        ui.require(cue::window_mode(player.window_.get()) == cue::DisplayMode::windowed,
                   "F11 did not restore windowed mode");

        cue::SettingsDraft clicked;
        clicked.values.gpu = "auto";
        ui.require(SDL_AddEventWatch(click_settings, nullptr), "Could not drive the setup window");
        const auto result = cue::settings_window(nullptr, cards, clicked);
        SDL_RemoveEventWatch(click_settings, nullptr);
        ui.require(result == cue::DialogResult::apply && clicked.values.gpu == discrete && !clicked.remember &&
                   clicked.values.display == cue::DisplayMode::borderless && clicked.video_selected && clicked.values.video == cue::VideoMode::remastered,
                   "Graphics setup clicks missed their labels");

        // The game overlay must take input on the original window, including
        // in fullscreen where the game viewport can be letterboxed.
        SDL_FlushEvent(SDL_EVENT_KEY_DOWN);
        ui.key(SDLK_F11);
        player.render();
        int w, h;
        auto* renderer = player.renderer_.get();
        ui.require(SDL_GetRenderLogicalPresentation(renderer, &w, &h, nullptr), "Missing game canvas");
#ifdef _WIN32
        constexpr int panel_height = 468;
#else
        constexpr int panel_height = 436;
#endif
        const auto press = [&](float x, float y) {
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = fullscreen_id;
            e.button.button = SDL_BUTTON_LEFT;
            ui.require(SDL_RenderCoordinatesToWindow(renderer, (w-592)/2+x, (h-panel_height)/2+y,
                       &e.button.x, &e.button.y) && SDL_PushEvent(&e), "Could not click the overlay");
        };
        press(500, panel_height-224);
        press(500, panel_height-163); // Soft
        press(500, panel_height-92); // Layout
        press(500, panel_height-125); // Adaptive
        press(510, panel_height-31);
        dialog_keys({SDLK_ESCAPE});
        ui.key(SDLK_F10);
        ui.require(cue::ViewSettings::load(file).layout == cue::Layout::adaptive &&
                   cue::ViewSettings::load(file).video == cue::VideoMode::soft &&
                   cue::window_mode(player.window_.get()) == cue::DisplayMode::borderless &&
                   player.video_filter_.mode() == cue::VideoMode::soft, "Fullscreen settings missed in-game clicks");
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
        fs::remove(scratch.directory / "achievements.ini");
    }

    void start_art_review()
    {
        require(SDL_SetWindowSize(player.window_.get(), 1280, 1040), "Review window resize failed");
        std::ofstream(output / "art.csv") << "scene,first_ms,repeat_ms,builds,hits,neural,portraits,fallback,bytes,evictions,peak_ms,buttons\n";
    }

    // Optional native-driver audit. Render both ways at the same playhead.
    // The source artwork must always retain its original layout and hit areas.
    void compare_art(const std::string& name, bool snapshots = true)
    {
        using enum cue::VideoMode;
        if (player.video_filter_.mode()!=original || !player.story_) return;
        const auto buttons = player.story_->buttons;
        const auto shown = player.shown_time_;
        const auto save = [&](const char* suffix) {
            if (!snapshots) return;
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
        if (capture || review_art) {
            const auto visit = ++visits[name];
            if (visit > 1) name += "-" + std::to_string(visit);
        }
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

    static Id visible_topic(const story::Game& game, Id question)
    {
        // A follow-up can appear under a different topic from its QUES record.
        for (const auto topic : game.data->witnesses.at(game.active).topics) {
            const auto choices = game.choices(topic);
            if (std::ranges::find(choices, question) != choices.end()) return topic;
        }
        throw std::runtime_error("Question unavailable " + std::to_string(question));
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
                const auto t = visible_topic(screen.game, c);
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

    // Load each decision as the save reader would, then ask its last question
    // through SDL. This includes alternate replies to the same question.
    void check_replies(const fs::path& path, bool ultrawide)
    {
        if (ultrawide) {
            player.settings_.layout = cue::Layout::adaptive;
            check(SDL_SetWindowSize(player.window_.get(),1280,540) && SDL_SyncWindow(player.window_.get()),
                  "Could not set the ultrawide reply test size");
            SDL_PumpEvents();
        }
        player.new_case();
        if (review_art) start_art_review();
        const auto routes = routes::read_replies(path);
        std::set<Id> questions;
        std::size_t cutaways = 0;
        auto& screen = *player.story_;
        const auto data = screen.game.data;
        const auto audit = [&](const std::string& name) {
            player.render();
            if (review_art) compare_art(name, capture);
        };
        for (const auto& [answer, commands] : routes) {
            const auto id = std::to_string(answer);
            const auto question = commands.back();
            questions.insert(question);
            const auto prior = std::span{commands}.first(commands.size()-1);
            screen.game = story::Game(data);
            screen.game.replay(prior, false);
            screen.topic = 0;
            screen.list = false;
            screen.reset_focus();
            player.title_ = false;
            player.restore_story_art();
            click(A::topic, visible_topic(screen.game, question));
            audit("question-" + id);
            if (player.settings_.layout==cue::Layout::adaptive)
                require(player.wide_.side,"Reply did not use the ultrawide case file");
            // Both the label and the speaker icon must be selectable.
            click(A::preview, question);
            require(screen.previewing == question, "Wrong preview before reply " + id);
            key(SDLK_S);
            require(!player.story_playing() && !screen.heard.contains(question),
                    "Interrupted preview consumed question before reply " + id);
            click(A::choose, question);
            require(player.story_playing() && screen.next && screen.next->last_reply == answer,
                    "Wrong pending reply " + id);
            if (const auto at = player.scene_sequence_->cutaway_at) {
                player.set_playing(false);
                player.paused_at_ = *at;
                player.playback();
                require(player.story_playing() && !player.scene_sequence_->cutaway_at &&
                        !player.story_layers_.empty() && screen.game.commands.size() == prior.size(),
                        "Cutaway lost the pending reply " + id);
                audit("cutaway-" + id);
                ++cutaways;
            }
            key(SDLK_S);
            require(!player.story_playing() && !screen.next && screen.game.commands == commands &&
                    screen.game.last_reply == answer, "Skipping changed reply " + id);
            audit("skipped-" + id);
        }
        require(questions.size() == data->questions.size() && cutaways == routes.size(),
                "Incomplete question or cutaway coverage");
        std::cout << routes.size() << " replies, " << questions.size() << " final questions, "
                  << cutaways << " prompt cutaways\n";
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
                restored.ending == copy.ending && restored.achievements == copy.achievements &&
                player.achievement_notice_.empty() && restored.active == copy.active && restored.promises == copy.promises &&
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
            using Award = story::Achievement;
            const auto outcome = both ? Award::second_degree : verdict == 5425 ? Award::acquitted : Award::manslaughter;
            require(player.achievement_notice_ == (both ? story::Achievements{outcome,Award::score_100} :
                    story::Achievements{outcome}), "Missing or duplicate achievement for an alternate verdict");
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
        for (const auto& item : view_items)
            require(player.dropdown(2).w >= 24 + player.bar_width(item.title) + 8 + player.bar_width(item.shortcut) + 13,
                    "View label overlaps its shortcut");
        for (const auto& award : cue::achievement_list)
            require(player.bar_width(award.description) <= 434, "Achievement description overlaps the checkmark");
        inspect("menu-view");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 312, menu_height+menu_padding+3.5f*menu_row_height);
        require(player.achievement_panel_ && !player.pending_ && player.media_.size() == 1,
                "Achievements changed the attached discs");
        if (player.music_) require(SDL_AudioStreamDevicePaused(player.music_->output.get()), "Office music kept playing");
        inspect("achievements-locked");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 270, 470);
        inspect("achievements-verdicts-locked");
        key(SDLK_RETURN);
        inspect("achievement-dismissed");
        key(SDLK_LEFT);
        inspect("achievement-score-100");
        key(SDLK_ESCAPE);
        key(SDLK_PAGEDOWN);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 90, 470);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 90, 185);
        inspect("achievement-secret");
        key(SDLK_ESCAPE);
        require(player.achievement_panel_.has_value(), "Esc from a portrait should return to the list");
        key(SDLK_N, SDL_KMOD_CTRL);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 540, 470);
        require(!player.achievement_panel_ && !player.story_->confirm && player.story_->game.commands == commands,
                "Achievement panel leaked input into the case");
        if (player.music_) require(!SDL_AudioStreamDevicePaused(player.music_->output.get()), "Office music stayed paused");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 304, 20);
        dialog_keys({SDLK_ESCAPE});
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 312, menu_height+menu_padding+4.5f*menu_row_height);
        require(!player.panel_pause_ && player.menu_ < 0 && !SDL_HasEvent(SDL_EVENT_KEY_DOWN) &&
                player.story_->game.commands == commands, "Clicking View / Keyboard shortcuts changed the case");
        if (player.music_) require(!SDL_AudioStreamDevicePaused(player.music_->output.get()), "Guide left music paused");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, 304, 20);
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

    void check_layouts()
    {
        using cue::Layout;
        player.new_case();
        player.render();
        require(player.canvas_.x==640 && !player.wide_.width, "Missing settings changed the original layout");
        const auto change = [&](SDL_Keycode direction, bool cancel = false) {
            restoration_keys({SDLK_TAB,SDLK_TAB,SDLK_TAB,direction,cancel ? SDLK_ESCAPE : SDLK_RETURN});
            key(SDLK_F10);
            player.render();
        };
        const auto resize = [&](int width, int height) {
            require(SDL_SetWindowSize(player.window_.get(),width,height) && SDL_SyncWindow(player.window_.get()),
                    "Could not resize the layout test window");
            SDL_PumpEvents();
            player.render();
        };
        const auto controls = [&]() {
            player.render();
            const auto& screen = *player.story_;
            for (int i=0; i<int(screen.buttons.size()); ++i) {
                const auto& b = screen.buttons[i].area;
                require(b.x>=0 && b.y>=0 && b.w>0 && b.h>0 && b.x+b.w<=player.canvas_.x+.1f &&
                        b.y+b.h<=player.canvas_.y+.1f, "Control falls outside the case canvas");
                for (float f : {.02f,.5f,.98f})
                    require(screen.hit(b.x+f*b.w,b.y+f*b.h)==i, "Control is covered by another action");
            }
        };
        resize(2560,1080);
        change(SDLK_RIGHT,true);
        require(player.settings_.layout==Layout::classic, "Cancel applied a new layout");
        change(SDLK_RIGHT);
        SDL_FRect bounds{};
        require(SDL_GetRenderLogicalPresentationRect(player.renderer_.get(),&bounds) &&
                std::abs(bounds.x-320)<1 && std::abs(bounds.w-1920)<1 && player.canvas_.x==960 &&
                cue::ViewSettings::load(player.settings_file_).layout==Layout::widescreen,
                "16:9 interface was not centered on an ultrawide display");
        const auto fixed = player.wide_.file;
        click(A::choose,story::visit);
        require(player.story_playing(),"Travel movie did not start");
        key(SDLK_SPACE);
        controls();
        require(fixed.w==192 && SDL_RectsEqualFloat(&fixed,&player.wide_.file) && !player.wide_.controls.h,
                "Travel moved the widescreen sidebar or reserved a redundant control strip");
        const auto time = player.playhead();
        change(SDLK_RIGHT);
        require(!player.playing_ && player.playhead()==time && player.canvas_.x==1280 &&
                cue::ViewSettings::load(player.settings_file_).layout==Layout::adaptive &&
                player.video_filter_.mode()==cue::VideoMode::original, "Layout change moved a paused frame or changed its filter");
        require(std::abs(player.wide_.picture.w/player.wide_.picture.h-4.f/3)<.001f, "Travel movie was stretched");
        controls();
        const auto ultrawide = player.wide_.file;
        resize(800,600);
        controls();
        const auto compact = player.wide_.file;
        click(A::play_pause);
        require(player.playing_,"Could not resume a travel movie");
        key(SDLK_S);
        click(A::topic,2001);
        for (auto size : {SDL_Point{800,600}, {1280,720}, {1280,800}, {1680,720}, {2560,1080}, {2560,720}}) {
            resize(size.x,size.y);
            controls();
            const auto& layout = player.wide_;
            require(std::abs(layout.picture.w/layout.picture.h-2)<.001f && player.story_->topic==2001,
                    "Resize changed the interview composition or topic");
            if (size.x==800) require(layout.horizontal && SDL_RectsEqualFloat(&compact,&layout.file),
                                     "Compact navigation moved between travel and the interview");
            if (size.x==2560 && size.y==1080) require(SDL_RectsEqualFloat(&ultrawide,&layout.file),
                                                     "Adaptive sidebar moved between travel and the interview");
            if (size.x==2560) require(layout.side && layout.width<=1290, "Ultrawide case file out of reach");
        }
        click(A::preview,2003);
        require(player.story_->previewing==2003, "Speaker did not preview its question");
        controls();
        const auto preview = player.wide_.picture;
        click(A::choose,2003);
        controls();
        require(player.story_playing() && SDL_RectsEqualFloat(&preview,&player.wide_.picture) &&
                player.scene_sequence_->cues.at(player.scene_sequence_->current).question==2003,
                "Asking a previewed question lost the caption or shifted the witness");
        for (auto size : {SDL_Point{800,600}, {1000,720}, {1280,720}, {2560,1080}}) {
            resize(size.x,size.y);
            controls();
            const auto& layout = player.wide_;
            const auto& buttons = player.story_->buttons;
            require(buttons.size()==3 && layout.controls.h>0, "Missing question space or duplicate playback controls");
            for (auto action : {A::play_pause,A::restart,A::skip}) {
                const auto button = std::ranges::find(buttons,action,&story::Button::action);
                SDL_FRect inside{};
                require(button!=buttons.end() && SDL_GetRectIntersectionFloat(&button->area,&layout.file,&inside) &&
                        SDL_RectsEqualFloat(&inside,&button->area),
                        "Playback command is outside the navigation area");
            }
        }
        click(A::restart);
        click(A::play_pause);
        require(!player.playing_,"Pause failed after a restart");
        const auto paused = player.playhead();
        SDL_Event close{};
        close.type = SDL_EVENT_MOUSE_BUTTON_UP;
        close.button.windowID = SDL_GetWindowID(player.window_.get());
        close.button.button = SDL_BUTTON_LEFT;
        require(SDL_RenderCoordinatesToWindow(player.renderer_.get(),player.canvas_.x/2.f+206,489,
                                              &close.button.x,&close.button.y) && SDL_PushEvent(&close),
                "Could not click the guide's Close button");
        dialog_keys({SDLK_ESCAPE}); // A missed click must fail the test without hanging the dialog.
        key(SDLK_F1);
        require(SDL_HasEvent(SDL_EVENT_KEY_DOWN) && !SDL_HasEvent(SDL_EVENT_MOUSE_BUTTON_UP) &&
                !player.panel_pause_ && !player.playing_ && player.playhead()==paused,
                "Close missed the resized shortcut guide or resumed the scene");
        SDL_FlushEvent(SDL_EVENT_KEY_DOWN);
        click(A::play_pause);
        require(player.playing_,"Resume failed after a restart");
        click(A::skip);
        require(player.story_->game.commands.back()==2003, "Question text missed its action");
        click(A::witnesses);
        if (player.story_playing()) key(SDLK_S);
        click(A::tapes);
        click(A::collection,0);
        controls();
        resize(1280,720);
        click(A::collection,1);
        require(player.office_->collection==1 && !player.active_tape(), "Tape collection changed into playback");
        controls();
        require(SDL_RectsEqualFloat(&fixed,&player.wide_.file), "Tape case file differs from fixed 16:9");
        click(A::documents);
        click(A::document,7);
        controls();
        require(SDL_RectsEqualFloat(&fixed,&player.wide_.file), "Report changed the sidebar width");
        resize(800,600);
        controls();
        require(SDL_RectsEqualFloat(&compact,&player.wide_.file), "Report moved compact navigation");
        click(A::document,8);
        require(player.office_->document_id==358, "Compact report list did not switch pages");
        click(A::document,7);
        resize(1280,720);
        const auto bar = player.document_bar();
        require(bar.track.x+bar.track.w<=fixed.x, "Scroll track overlaps navigation");
        pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,bar.thumb.x+5,bar.thumb.y+3);
        pointer(SDL_EVENT_MOUSE_MOTION,bar.thumb.x+5,bar.down.y);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP,bar.thumb.x+5,bar.down.y);
        require(player.office_->document_y==bar.limit,"Scrolled report did not reach the bottom");
        change(SDLK_RIGHT);
        require(player.canvas_.x==640 && player.office_->document_y==bar.limit, "Switching back to Classic lost report position");
        change(SDLK_LEFT);
        click(A::document,8);
        require(player.office_->document_id==358 && !player.office_->document_y, "Report list did not switch pages");
        click(A::documents);
        click(A::trial);
        controls();
        click(A::cancel);
        resize(1280,720);
        route(routes::no_promises);
        controls();
        choose(story::call);
        controls();
        require(SDL_RectsEqualFloat(&fixed,&player.wide_.file), "Courtroom changed the sidebar width");
        require(player.story_->game.active==0, "Widescreen trial did not call Ruby");
        key(SDLK_M);
        player.render();
        require(player.canvas_.x==800 && !player.wide_.width, "Movie browser inherited the case coordinates");
        key(SDLK_F2);
        player.render();
        require(player.canvas_.x==960 && player.wide_.width, "Returning to the case lost its layout");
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
        key(SDLK_F6);
        require(!player.playing_ && player.playhead() == paused && player.shown_time_ == timestamp &&
                player.texture_->w == 512 && player.prepared_frame_.rgba.empty(), "F6 moved a paused frame");
        key(SDLK_F5);
        require(!player.playing_ && player.playhead() == paused && player.shown_time_ == timestamp &&
                player.texture_->w == 256, "F5 did not restore the paused source frame");
        dialog_keys({SDLK_ESCAPE});
        key(SDLK_F10);
        require(!player.playing_ && player.playhead() == paused && player.shown_time_ == timestamp,
                "Settings moved a paused frame");
        restoration_keys({SDLK_RIGHT, SDLK_RETURN});
        key(SDLK_F10);
        require(player.video_filter_.mode() == cue::VideoMode::soft &&
                player.texture_->w == 512 && player.texture_->h == 384, "Soft did not refresh paused frame");
        inspect("ruby-street-soft");
        restoration_keys({SDLK_LEFT, SDLK_RETURN});
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, settings_button.x+20, 20);
        require(player.video_filter_.mode() == cue::VideoMode::original && player.texture_->w == 256 &&
                player.texture_->h == 192 && player.shown_time_ == timestamp && player.playhead() == paused &&
                !player.playing_, "Original did not restore the same paused frame");
        player.set_playing(running);
        key(SDLK_F6);
        require(running && player.playing_ && player.shown_time_ == timestamp && player.texture_->w == 512,
                "F6 interrupted a playing scene");
        key(SDLK_F5);
        require(player.playing_ && player.shown_time_ == timestamp && player.texture_->w == 256,
                "F5 interrupted a playing scene");
        dialog_keys({SDLK_ESCAPE});
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, settings_button.x+20, 20);
        require(player.playing_ == running && player.shown_time_ == timestamp, "Settings lost playback state");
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
        if (review_art) start_art_review();
        key(SDLK_P, SDL_KMOD_ALT);
        inspect("menu-playback");
        key(SDLK_RETURN);
        require(player.menu_ == -1 && player.story_playing(), "Playback menu stopped the scene");
        require(!player.playing_, "Pause");
        const auto paused = player.playhead();
        key(SDLK_V, SDL_KMOD_ALT);
        key(SDLK_END);
        key(SDLK_UP);
        key(SDLK_RETURN);
        require(player.achievement_panel_.has_value(), "Keyboard View / Achievements");
        key(SDLK_ESCAPE);
        require(!player.playing_ && player.playhead() == paused, "Achievements resumed a paused scene");
        dialog_keys({SDLK_SPACE, SDLK_S, SDLK_F1});
        key(SDLK_F1);
        require(!SDL_HasEvent(SDL_EVENT_KEY_DOWN) && !player.panel_pause_ && !player.playing_ &&
                player.playhead() == paused && player.story_playing(), "Shortcut guide moved a paused scene");
        key(SDLK_SPACE);
        require(player.playing_, "Resume");
        dialog_keys({SDLK_ESCAPE});
        key(SDLK_F1);
        require(!SDL_HasEvent(SDL_EVENT_KEY_DOWN) && !player.panel_pause_ && player.playing_ &&
                player.story_playing(), "Closing the shortcut guide interrupted a running scene");
        player.action(Action::achievements);
        require(!player.playing_ && player.achievement_panel_, "Achievements did not pause playback");
        key(SDLK_ESCAPE);
        require(player.playing_ && player.story_playing(), "Achievements did not resume playback");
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
        require(player.achievements_.earned().empty(), "Premature achievement");
        require(player.story_->topic == 3501, "Looper did not open his topic");
        inspect("looper-active");
        choose(3501);
        require(player.achievement_notice_ == story::Achievements{story::Achievement::surprise_witness},
                "Missing unlock notice");
        inspect("achievement-notice");
        const auto notice = player.notice_area_;
        require(notice.w > 0 && notice.h > 0, "Unlock notice did not appear after testimony");
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, notice.x+notice.w-25, notice.y+12);
        require(player.achievement_panel_ && player.achievement_notice_.empty(), "Clicking View did not open achievements");
        key(SDLK_ESCAPE);
        route(std::span{looper_court}.subspan(2));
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
        require(!player.achievements_.earned().contains(story::Achievement::first_degree),
                "An achievement spoiled the verdict during playback");
        key(SDLK_ESCAPE);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 345,
                "Interrupting the second confrontation lost James's confession");
        key(SDLK_RETURN);
        require(player.story_playing() && player.scene_sequence_->cues.at(player.scene_sequence_->current).asset == 306,
                "Interrupting the confession skipped the courtroom response");
        key(SDLK_S);
        const auto interrupted_ending = player.story_->game;
        require(player.achievement_notice_ == story::Achievements{story::Achievement::verdict, story::Achievement::called_it,
                story::Achievement::score_75, story::Achievement::first_degree} && player.achievements_.earned().size() == 6,
                "Expected all four new awards in one verdict notice");
        inspect("achievement-verdict-notice");
        require(player.notice_area_.h > notice.h, "Grouped notice did not grow to fit the names");
        player.notice_until_ = SDL_GetTicks();
        player.render();
        require(!player.notice_area_.w, "Expired notice still accepts clicks");
        key(SDLK_L, SDL_KMOD_CTRL);
        require(player.story_->game.commands.back() == 4028, "Could not restore the first confrontation");
        choose(4044, true);
        require(player.achievement_notice_.empty(), "Replaying an ending announced duplicate achievements");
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
        require(player.achievement_notice_ == story::Achievements{story::Achievement::dismissed},
                "Missed the directed ruling or credited a jury verdict");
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
        const auto progress = player.settings_file_.parent_path() / "achievements.ini";
        require(player.achievements_.earned().size() == cue::achievement_list.size() &&
                cue::AchievementLog(progress).earned() == player.achievements_.earned(),
                "Achievement progress did not survive new cases, restores and alternate slots");
        player.action(Action::achievements);
        inspect("achievements-complete");
        key(SDLK_RIGHT);
        inspect("achievements-verdicts-complete");
        key(SDLK_LEFT);
        key(SDLK_RETURN);
        inspect("achievement-three-sides");
        key(SDLK_RIGHT);
        inspect("achievement-witness");
        key(SDLK_ESCAPE);
        key(SDLK_ESCAPE);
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
    const storage::SaveStage prefs(output / "story-settings");
    const auto progress = prefs.directory / "achievements.ini";
    Player player(launch, prefs.directory / "save");
    if (argc == 5 && enabled("--test-layouts")) {
        player.open_discs(std::array{fs::path(argv[1]),fs::path(argv[4])},OpenMode::preview);
        StoryDriver{player,output,false}.check_layouts();
        fs::remove(progress);
        return 0;
    }
    if (argc >= 4 && std::string_view(argv[3]) == "--test-replies") {
        if (argc < 6) throw std::runtime_error("--test-replies requires Disc 2 and the reply routes file");
        player.open_discs(std::array{fs::path(argv[1]), fs::path(argv[4])}, OpenMode::preview);
        StoryDriver{player, output, enabled("--capture"), launch.hidden}.check_replies(argv[5],enabled("--ultrawide"));
        fs::remove(progress);
        return 0;
    }
    player.open_discs(std::array{fs::path(argv[1])});
    StoryDriver{player, output, enabled("--capture"), launch.hidden}.play();
    fs::remove(progress);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
