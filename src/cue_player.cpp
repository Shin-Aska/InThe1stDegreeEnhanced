// SPDX-License-Identifier: GPL-3.0-only
#include "achievement_panel.hpp"
#include "case_checkpoint.hpp"
#include "courtroom_rules.hpp"
#include "cue_midi.hpp"
#include "cue_movie.hpp"
#include "disc_paths.hpp"
#include "display.hpp"
#include "menu_theme.hpp"
#include "mohawk.hpp"
#include "save_stage.hpp"
#include "scene_composite.hpp"
#include "sha256.hpp"
#include "settings_window.hpp"
#include "story_screen.hpp"
#include "video_filter.hpp"
#include "view_settings.hpp"

#include <SDL3/SDL.h>
#ifndef IN1D_STORY_TEST
#include <SDL3/SDL_main.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

namespace fs = std::filesystem;

constexpr float canvas_width = 800;
constexpr float canvas_height = 520;
constexpr float menu_height = 40;
constexpr float menu_row_height = 27, menu_padding = 6;
constexpr SDL_FRect settings_button{343, 0, 139, menu_height};
constexpr float row_height = 24;
constexpr int visible_movies = 16;
constexpr SDL_FRect stage{16, 54, 768, 420};
constexpr SDL_FRect office_rail{16, 54, 252, 420};
constexpr SDL_FRect office_preview{280, 88, 504, 386};
constexpr SDL_FRect collection_back{24, 92, 236, 24};
constexpr SDL_FRect preview_back{722, 55, 62, 25};
constexpr SDL_FRect ask_questions{659, 55, 125, 25};
constexpr SDL_FRect go_to_trial_button{546, 55, 103, 25};
constexpr SDL_FRect close_arguments_button{590, 55, 122, 25};
constexpr SDL_FRect submit_case_button{604, 411, 156, 36};
constexpr SDL_FRect replay_verdict_button{580, 411, 180, 36};
constexpr SDL_FRect new_case_button{424, 411, 144, 36};
constexpr SDL_FRect trial_stage{16, 88, 768, 386};
constexpr float office_row_y = 120;
constexpr float office_row_height = 28;
constexpr int visible_office_rows = 12;
constexpr float interview_row_y = 94;
constexpr float interview_row_height = 60;
constexpr int visible_interview_rows = 6;
constexpr int positioned_scene_width = 640;
constexpr int positioned_scene_height = 480;

using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
using Audio = std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>;

using checkpoint::OfficeShelf;

struct OfficeTab {
    OfficeShelf shelf;
    const char* title;
    SDL_FRect box;
};

constexpr OfficeTab office_tabs[]{
    {OfficeShelf::witnesses, "Witnesses", {22, 61, 85, 28}},
    {OfficeShelf::tapes, "Tapes", {111, 61, 55, 28}},
    {OfficeShelf::documents, "Documents", {170, 61, 92, 28}},
};

struct OfficeDesk {
    struct ScrollPress {
        int steps; // Zero while dragging the thumb.
        float grab_y;
        Uint64 repeat_at;
    };
    mohawk::OfficeCatalog catalog;
    cue::Artwork art;
    std::optional<ScrollPress> scroll_press;
    cue::Artwork document;
    OfficeShelf shelf = OfficeShelf::witnesses;
    std::optional<int> collection;
    std::string detail;
    std::uint16_t document_id = 0;
    float document_y = 0;

    const std::vector<mohawk::OfficeCollection>& collections() const
    {
        return shelf == OfficeShelf::witnesses ? catalog.witnesses : catalog.tapes;
    }

    int rows() const
    {
        if (shelf == OfficeShelf::documents) return static_cast<int>(catalog.documents.size());
        const auto& groups = collections();
        return static_cast<int>(collection ? groups[*collection].clips.size() : groups.size());
    }

    std::string_view label(int row) const
    {
        if (shelf == OfficeShelf::documents) return catalog.documents[row].title;
        const auto& groups = collections();
        return collection ? groups[*collection].clips[row].title : groups[row].title;
    }
};

struct SceneCue {
    std::uint16_t disc;
    std::uint16_t asset;
    mohawk::SceneStep step;
    std::uint16_t entry_music = 0;
    // A spoken question and the steps in its answer share one ASET callback.
    bool starts_asset = false;
    story::Id question = 0;
};

enum class SceneDestination { courtroom, interview_followup, verdict, asset_preview, disc_story };
enum class ReelMode { idle, logos, attract, intro, turn, preview, replay, credits };

struct SceneSequence {
    SceneDestination destination;
    std::vector<SceneCue> cues;
    std::size_t current = 0;
    double deadline = 0;
    std::optional<double> narration_end;
    std::optional<std::size_t> media_start;
    std::optional<double> cutaway_at;
    std::uint16_t suspended_music = 0;
};

struct SceneMusic {
    SceneMusic(std::uint16_t id, Audio stream) : resource(id), output(std::move(stream)) {}

    std::uint16_t resource;
    Audio output;
    bool end = false;
    std::vector<std::byte> pending;
};

struct SceneLayer {
    cue::Artwork texture;
    SDL_Rect position;
    bool overlay;
};

struct InterviewTurn {
    std::uint16_t question;
    std::uint16_t followup;
    std::vector<SceneCue> answer;
    std::vector<mohawk::InterviewQuestion> next_questions;
    double prompt_seconds;
    bool showing_answer = false;
};

struct TrialResult {
    checkpoint::VerdictPosition position;
    courtroom::Score score;
};

struct InterviewDesk {
    int rows() const
    {
        if (topic) return static_cast<int>(questions.size());
        if (witness) return static_cast<int>(witnesses[*witness].topics.size());
        return static_cast<int>(witnesses.size());
    }

    std::string_view label(int row) const
    {
        if (topic) return questions[row].text;
        if (witness) return witnesses[*witness].topics[row].title;
        return witnesses[row].name;
    }

    mohawk::InterviewLocation location;
    mohawk::Archive shared;
    mohawk::Archive assets;
    mohawk::Archive audio;
    cue::Artwork art;
    std::vector<mohawk::InterviewWitness> witnesses;
    std::optional<int> witness;
    std::optional<int> topic;
    std::optional<std::uint16_t> followup;
    std::vector<mohawk::InterviewQuestion> questions;
    std::optional<InterviewTurn> turn;
};

void check(bool result, const char* operation)
{
    if (!result) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

fs::path path_from_utf8(std::string_view text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

fs::path user_file(const char* filename)
{
    // Keep the original native preview's save directory across the rename.
    const std::unique_ptr<char, decltype(&SDL_free)> folder(
        SDL_GetPrefPath("InThe1stDegreeRebuilt", "Native"), SDL_free);
    if (!folder) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not locate the preferences folder: %s", SDL_GetError());
        return {};
    }
    return path_from_utf8(folder.get()) / filename;
}

fs::path last_case(const fs::path& settings_file)
{
    if (settings_file.empty()) return {};
    const auto folder = settings_file.parent_path();
    std::ifstream input(folder / "last-case.txt", std::ios::binary);
    std::string line;
    if (std::getline(input, line) && line.find('\0') == line.npos) {
        try {
            const auto path = path_from_utf8(line);
            if (path.is_absolute() && path.has_filename()) return path;
        } catch (const std::system_error&) {
            // A damaged preference should not hide the original save.
        }
    }
    return folder / "case.in1d";
}

fs::path new_case_name()
{
    SDL_Time now;
    SDL_DateTime local;
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &local, true)) return "Case.in1d";
    char name[64];
    SDL_snprintf(name, sizeof name, "Case %04d-%02d-%02d %02d-%02d-%02d.in1d",
                 local.year, local.month, local.day, local.hour, local.minute, local.second);
    return name;
}

struct Sdl {
    explicit Sdl(bool audio)
    {
        SDL_SetAppMetadata("In the 1st Degree Enhanced", IN1D_VERSION, "io.github.shin_aska.InThe1stDegreeEnhanced");
        check(SDL_Init(SDL_INIT_VIDEO), "Could not initialize SDL3");
        if (audio && !SDL_InitSubSystem(SDL_INIT_AUDIO)) SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "%s", SDL_GetError());
    }
    ~Sdl() { SDL_Quit(); }
};

struct Scene {
    std::string archive;
    std::uint16_t bitmap;
    std::uint16_t palette;
    SDL_Rect aperture;
};

struct AssetReference {
    std::uint16_t disc;
    std::uint16_t id;
};

struct Launch {
    // Allow a hidden playback benchmark to use the normal renderer.
    bool hidden = false;
    fs::path disc;
    fs::path additional_disc;
    fs::path case_file;
    std::string soundfont;
    std::string movie;
    std::optional<Scene> scene;
    std::optional<AssetReference> asset;
    std::string snapshot;
    double time = 0;
    std::optional<cue::VideoMode> video;
    std::vector<cue::GraphicsDevice> devices;
    std::string gpu;
    bool raw = false;
    bool resume = false;
};

void usage(std::ostream& out)
{
    out << "Usage: InThe1stDegreeEnhanced [disc.cue|disc.iso [path/to/movie.mov]] [options]\n"
           "  --version                      Print the player version and exit\n"
           "  --with-disc <disc.cue|disc.iso>  Open the other game disc (also --with-cue)\n"
           "  --resume                       Load the last case or the specified --case-file\n"
           "  --case-file <save>             Save and load this file without file dialogs\n"
           "  --soundfont <bank.sf2>         Override the bundled General MIDI bank\n"
           "  --video <original|soft|ai|remastered>  Visual mode for this session\n"
           "                                 ai = Smart Upscale, remastered = Neural Restoration\n"
           "  --list-gpus                    List graphics processor IDs and exit\n"
           "  --gpu <auto|ask|id>            System default, open Settings, or choose a GPU for this session\n"
           "  --asset <disc-number> <id>     Preview an ASET sequence\n"
           "  --scene <archive.mhk> <tBMP> <tPAL> <x> <y> <width> <height>\n"
           "  --raw                         Show the movie without its tape scene\n"
           "  --snapshot <image.bmp> [--at <seconds>]\n";
}

template<class Number>
Number number(std::string_view text)
{
    Number value{};
    const auto last = text.data() + text.size();
    const auto result = std::from_chars(text.data(), last, value);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(static_cast<double>(value))) {
        throw std::runtime_error("Invalid number: " + std::string(text));
    }
    return value;
}

Launch arguments(int argc, char** argv)
{
    Launch launch;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const auto next = [&]() -> std::string_view {
            if (++i >= argc) throw std::runtime_error("Missing value for " + std::string(arg));
            return argv[i];
        };
        if ((arg == "--with-disc" || arg == "--with-cue") && launch.additional_disc.empty()) {
            launch.additional_disc = path_from_utf8(next());
        } else if (arg == "--case-file" && launch.case_file.empty()) {
            launch.case_file = path_from_utf8(next());
        } else if (arg == "--soundfont" && launch.soundfont.empty()) {
            launch.soundfont = next();
            if (!fs::is_regular_file(path_from_utf8(launch.soundfont)))
                throw std::runtime_error("SoundFont file not found: " + launch.soundfont);
        } else if (arg == "--gpu") {
            launch.gpu = next();
            if (launch.gpu != "ask" && !cue::valid_gpu_id(launch.gpu))
                throw std::runtime_error("Expected auto, ask or a GPU ID from --list-gpus");
        } else if (arg == "--video") {
            launch.video = cue::parse_video_mode(next());
            if (!launch.video) throw std::runtime_error("Expected original, soft, ai or remastered for --video");
        } else if (arg == "--no-denoise" || arg == "--no-face-detail") {
            // Older shortcuts may include these retired switches.
            continue;
        } else if (arg == "--resume") {
            launch.resume = true;
        } else if (arg == "--asset" && !launch.asset) {
            launch.asset = AssetReference{number<std::uint16_t>(next()), number<std::uint16_t>(next())};
        } else if (arg == "--scene") {
            launch.scene = Scene{std::string(next()), number<std::uint16_t>(next()), number<std::uint16_t>(next()),
                {number<int>(next()), number<int>(next()), number<int>(next()), number<int>(next())}};
        } else if (arg == "--at") {
            launch.time = number<double>(next());
        } else if (arg == "--snapshot") {
            launch.snapshot = next();
        } else if (arg == "--raw") {
            launch.raw = true;
        } else if (!arg.starts_with('-') && launch.disc.empty()) {
            launch.disc = path_from_utf8(arg);
        } else if (!arg.starts_with('-') && launch.movie.empty()) {
            launch.movie = arg;
        } else {
            throw std::runtime_error("Unknown argument: " + std::string(arg));
        }
    }
    if (launch.time < 0 || (launch.time != 0 && launch.snapshot.empty())) throw std::runtime_error("Use --at with --snapshot");
    if ((launch.scene || launch.asset || (!launch.snapshot.empty() && !launch.resume) || !launch.additional_disc.empty()) &&
        launch.disc.empty()) {
        throw std::runtime_error("Supply a CUE sheet or ISO image");
    }
    if (launch.asset && (launch.resume || !launch.movie.empty() || launch.raw)) {
        throw std::runtime_error("Use --asset by itself to select media from a disc");
    }
    if (launch.resume && !launch.movie.empty()) throw std::runtime_error("Use --resume without a movie path");
    if (launch.scene && (launch.movie.empty() || launch.raw)) throw std::runtime_error("Use --scene with a movie and omit --raw");
    if (launch.time != 0 && launch.movie.empty()) throw std::runtime_error("Supply a movie path for --at");
    return launch;
}

bool contains(const SDL_FRect& box, float x, float y)
{
    const SDL_FPoint point{x, y};
    return SDL_PointInRectFloat(&point, &box);
}

// DEGREE 11:078d / 08a5 and 54:18a4. Keep pixel offsets in saved cases.
// The last scroll position can be less than a full step from the previous one.
struct DocumentBar {
    const story::DocumentLayout& layout;
    int limit, steps, position;
    SDL_FRect up, track, down, thumb;
    float travel;

    DocumentBar(const story::DocumentLayout& doc, const OfficeDesk& desk, const SDL_FRect* page = nullptr)
        : layout(doc), limit(std::max(0, desk.document->h - doc.height)),
          steps((limit + doc.step - 1) / doc.step),
          position(desk.document_y >= limit ? steps : int(desk.document_y) / doc.step),
          up{float(doc.exit_x), 40.f + doc.rail_top, 15, 16},
          track{up.x, up.y + up.h, 15, float(doc.rail_bottom - doc.rail_top - 32)},
          down{up.x, track.y + track.h, 15, 16},
          thumb{up.x + 1, track.y + 1, 13, 15}, travel(track.h - thumb.h - 2)
    {
        if (page) {
            up = {page->x+page->w+2, page->y+2, 15, 16};
            track = {up.x, up.y+16, 15, page->h-36};
            down = {up.x, track.y+track.h, 15, 16};
            thumb = {up.x+1, track.y+1, 13, 15};
            travel = track.h-thumb.h-2;
        }
        if (steps) thumb.y += std::round(travel * position / steps);
    }

    int offset(int index) const
    {
        return std::min(limit, std::clamp(index, 0, steps) * layout.step);
    }

    int drag(float top) const
    {
        const float fraction = std::clamp((top - track.y - 1) / travel, 0.f, 1.f);
        return offset(int(std::round(fraction * steps)));
    }

    int increment(SDL_FPoint point) const
    {
        if (SDL_PointInRectFloat(&point, &up)) return -1;
        if (SDL_PointInRectFloat(&point, &down)) return 1;
        if (SDL_PointInRectFloat(&point, &track)) {
            if (point.y < thumb.y) return -layout.page;
            if (point.y >= thumb.y + thumb.h) return layout.page;
        }
        return 0;
    }
};

bool within_canvas(const SDL_Rect& area, int width, int height)
{
    return area.x >= 0 && area.y >= 0 && area.w > 0 && area.h > 0 && area.x <= width && area.y <= height &&
        area.w <= width - area.x && area.h <= height - area.y;
}

SDL_FRect cover_source(float width, float height, const SDL_FRect& destination)
{
    const auto scale = std::max(destination.w / width, destination.h / height);
    const auto w = destination.w / scale;
    const auto h = destination.h / scale;
    return {(width - w) / 2, (height - h) / 2, w, h};
}

void list_movies(disc::Image& image, const std::string& directory, std::vector<std::string>& movies, int depth = 0)
{
    if (depth == 32) throw std::runtime_error("Cyclic or invalid ISO 9660 directory structure");
    for (const auto& entry : image.list(directory)) {
        const auto path = directory.empty() ? entry.name : directory + '/' + entry.name;
        if (entry.is_directory) {
            list_movies(image, path, movies, depth + 1);
        } else if (entry.name.size() >= 4 && std::ranges::equal(
            std::string_view(entry.name).substr(entry.name.size() - 4), std::string_view(".mov"),
            [](unsigned char actual, unsigned char expected) { return std::tolower(actual) == expected; })) {
            movies.push_back(path);
        }
    }
}

struct DiscMedia {
    explicit DiscMedia(const fs::path& path) : source(fs::absolute(path)), image(source)
    {
        list_movies(image, {}, movies);
        std::ranges::sort(movies);

        const auto& label = image.volume_label();
        if (label != "1STDEGREE1" && label != "1STDEGREE2") return;
        number = static_cast<std::uint16_t>(label.back() - '0');
        const auto suffix = std::to_string(number);
        const auto resources = "RSRC" + suffix + '/';
        shared = resources + "SHARED.MHK";
        assets = resources + "ASSETLI" + suffix + ".MHK";
        graphics = resources + "AL236_" + suffix + ".MHK";
        mohawk::Archive archive(image.open_file(assets));
        for (const auto& entry : archive.resources()) {
            if (entry.type != "ASET" || entry.size < 76) continue;
            for (auto& tape : mohawk::read_tape_assets(archive.read(entry.type, entry.id))) {
                const auto movie = "MOVIES" + suffix + '/' + tape.movie;
                if (std::ranges::binary_search(movies, movie)) tapes.try_emplace(movie, std::move(tape));
            }
        }
    }

    std::string archive_digest(std::string_view path)
    {
        auto file = image.open_file(path);
        Sha256 hash;
        std::array<std::byte, 65536> buffer;
        while (const auto size = file.read(buffer)) hash.update(std::span(buffer).first(size));
        return hash.hex_digest();
    }

    fs::path source;
    disc::Image image;
    std::uint16_t number = 0;
    std::vector<std::string> movies;
    std::map<std::string, mohawk::MovieAsset, std::less<>> tapes;
    std::string shared;
    std::string assets;
    std::string graphics;
};

using DiscSet = std::vector<std::unique_ptr<DiscMedia>>;

DiscMedia* find_disc(const DiscSet& discs, std::uint16_t number)
{
    const auto found = std::ranges::find_if(discs, [number](const auto& disc) { return disc->number == number; });
    return found == discs.end() ? nullptr : found->get();
}

void validate_disc_pair(DiscMedia& first, DiscMedia& second)
{
    if (first.number != 1 || second.number != 2) {
        throw std::runtime_error("Select one file for Disc 1 and one for Disc 2");
    }
    if (first.archive_digest(first.shared) != second.archive_digest(second.shared)) {
        throw std::runtime_error("The discs contain different case data");
    }
}

void append_catalog(const DiscMedia& disc, std::vector<std::string>& movies, std::vector<std::string>& tapes)
{
    movies.insert(movies.end(), disc.movies.begin(), disc.movies.end());
    for (const auto& [path, tape] : disc.tapes) tapes.push_back(path);
}

enum class OpenMode { play, setup, remembered, preview };
enum class FileSelection { open_media, setup_other, resume_disc, start_trial, submit_trial, story_trial, save_case, load_case };

struct Selection {
    std::atomic<bool> ready = false;
    std::vector<fs::path> paths;
    std::string error;
    FileSelection purpose = FileSelection::open_media;
    std::uint16_t number = 0;
    cue::DiscPaths choices;
    fs::path case_path; // Keep the selected save through any replacement disc prompts.
};

void SDLCALL selected_files(void* userdata, const char* const* files, int)
{
    const std::unique_ptr<std::shared_ptr<Selection>> owner(static_cast<std::shared_ptr<Selection>*>(userdata));
    auto& result = **owner;
    try {
        if (!files) {
            result.error = SDL_GetError();
            if (result.error.empty()) result.error = "Could not open the file dialog";
        } else {
            // Some dialog backends report cancellation as one empty filename.
            for (; *files; ++files)
                if (**files) result.paths.push_back(path_from_utf8(*files));
        }
    } catch (...) {
        // A file dialog callback must return to SDL even if the selection cannot be stored.
        result.paths.clear();
    }
    result.ready.store(true, std::memory_order_release);
}

enum class Action { open_disc, new_case, save_case, resume_case, browse, browse_tapes, quit, play_pause, restart,
                    office, interviews, courtroom, achievements, shortcuts, fullscreen, settings };

struct Item { const char* title; const char* shortcut; Action action; };
constexpr Item file_items[]{{"Open discs...", "Ctrl+O", Action::open_disc}, {"Browse movies", "M", Action::browse},
    {"Browse tapes", "Ctrl+T", Action::browse_tapes}, {"Save case...", "Ctrl+S", Action::save_case},
    {"Load case...", "Ctrl+L", Action::resume_case}, {"New case", "Ctrl+N", Action::new_case}, {"Quit", "", Action::quit}};
constexpr Item playback_items[]{{"Play / Pause", "Space", Action::play_pause}, {"Restart", "R", Action::restart}};
constexpr Item view_items[]{{"Office", "F2", Action::office}, {"Interviews", "F3", Action::interviews},
    {"Courtroom", "F4", Action::courtroom}, {"Achievements", "", Action::achievements},
    {"Keyboard shortcuts", "F1", Action::shortcuts}};

struct Menu { const char* title; SDL_FRect tab; std::span<const Item> items; float dropdown_width = 228; };
constexpr std::array menus{
    Menu{"File", {4, 0, 86, menu_height}, file_items},
    Menu{"Playback", {90, 0, 161, menu_height}, playback_items},
    Menu{"View", {251, 0, 92, menu_height}, view_items},
};
using namespace cue::menu;

class Player {
#ifdef IN1D_STORY_TEST
    friend struct StoryDriver;
    std::size_t test_presentations_ = 0;
    bool test_composited_ = false;
#endif
public:
    Player(const Launch& launch, const fs::path& settings_file, const fs::path& disc_file = {})
        : window_(SDL_CreateWindow("In the 1st Degree Enhanced",
            launch.asset || !launch.movie.empty() ? 1000 : 960,
            launch.asset || !launch.movie.empty() ? 650 : 780,
            launch.snapshot.empty() && !launch.hidden ? (SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY) :
                SDL_WINDOW_HIDDEN), SDL_DestroyWindow),
          renderer_(window_ ? SDL_CreateRenderer(window_.get(), launch.snapshot.empty() ? nullptr : "software") : nullptr, SDL_DestroyRenderer),
          settings_file_(settings_file), settings_(cue::ViewSettings::load(settings_file)),
          achievements_(settings_file.empty() ? fs::path{} : settings_file.parent_path() / "achievements.ini"),
          devices_(launch.devices), active_gpu_(launch.gpu.empty() ? "auto" : launch.gpu),
          disc_file_(disc_file), disc_paths_(cue::DiscPaths::load(disc_file)),
          scene_override_(launch.scene), case_file_(launch.case_file),
          last_case_(case_file_.empty() ? last_case(settings_file) : fs::path{}), soundfont_(launch.soundfont),
          raw_(launch.raw), snapshot_mode_(!launch.snapshot.empty())
    {
        check(window_ && renderer_, "Could not create the player window");
        set_window_icon(window_.get());
        check(SDL_SetWindowMinimumSize(window_.get(), 640, 416), "Could not set the minimum window size");
        check(SDL_SetRenderLogicalPresentation(renderer_.get(), static_cast<int>(canvas_width), static_cast<int>(canvas_height),
            SDL_LOGICAL_PRESENTATION_LETTERBOX), "Could not set the playback canvas");
        video_filter_.select(launch.video.value_or(settings_.video));
        check_gpu();
        if (!snapshot_mode_ && !launch.hidden) {
            fit_default_window(settings_.layout);
            cue::apply_display(window_.get(), settings_.display, settings_.monitor);
        }
    }

    void open_saved_discs()
    {
        // Only the office disc is required at launch. The trial disc may be offline.
        const auto try_first = [&](const fs::path& path) {
            if (path.empty()) return false;
            try {
                open_discs(std::span{&path, 1}, OpenMode::remembered);
                return true;
            } catch (const std::exception&) {
                return false;
            }
        };
        if (try_first(disc_paths_.first)) return;
        if (!disc_paths_.second.empty()) {
            for (const auto& path : cue::neighboring_discs(disc_paths_.second, 1)) {
                if (path != disc_paths_.first && try_first(path)) return;
            }
        }
        if (!disc_paths_.first.empty()) status_ = "Saved Disc 1 unavailable. Locate its CUE sheet or ISO image to continue.";
        choose_disc(FileSelection::open_media, disc_paths_.first.empty() ? 0 : 1);
    }

    void open_discs(std::span<const fs::path> paths, OpenMode mode = OpenMode::play)
    {
        if (paths.empty() || paths.size() > 2) throw std::runtime_error("Select one or both game discs");
        DiscSet media;
        for (const auto& path : paths) media.push_back(std::make_unique<DiscMedia>(path));
        auto& selected = *media.front();
        if (mode == OpenMode::remembered && selected.number != 1)
            throw std::runtime_error("The saved location does not contain Disc 1");
        if (media.size() == 1 && selected.number &&
            (mode == OpenMode::setup || (mode == OpenMode::play && !disc_file_.empty() && selected.number == 1))) {
            if (auto other = locate_other_disc(selected)) {
                media.push_back(std::move(other));
            } else if (mode == OpenMode::setup) {
                // Keep the current case intact until the user finishes the second picker.
                cue::DiscPaths choices;
                (selected.number == 1 ? choices.first : choices.second) = selected.source;
                choose_disc(FileSelection::setup_other, selected.number == 1 ? 2 : 1, choices);
                return;
            }
        }
        replace_discs(std::move(media));
        if (mode != OpenMode::preview && media_.front()->number == 1) {
            start_story(!snapshot_mode_);
            remember_discs();
        }
    }

private:
    void remember_discs()
    {
        if (disc_file_.empty()) return;
        auto paths = disc_paths_;
        if (const auto* first = find_disc(media_, 1)) paths.first = first->source;
        if (const auto* second = find_disc(media_, 2)) paths.second = second->source;
        if (paths == disc_paths_) return;
        paths.save(disc_file_);
        disc_paths_ = std::move(paths);
    }

    void replace_discs(DiscSet media)
    {
        if (media.size() == 2) {
            if (media.front()->number == 2) std::swap(media.front(), media.back());
            validate_disc_pair(*media.front(), *media.back());
        }

        std::vector<std::string> movies;
        std::vector<std::string> tapes;
        for (const auto& disc : media) append_catalog(*disc, movies, tapes);
        panel_pause_.reset(); // A successful load replaces the paused scene and its audio.
        clear_movie();
        stop_scene_music();
        artwork_.clear();
        media_ = std::move(media);
        achievement_notice_.clear();
        story_.reset();
        title_ = false;
        reel_mode_ = ReelMode::idle;
        tapes_left_.clear();
        story_art_.reset();
        story_layers_.clear();
        movies_ = std::move(movies);
        tape_names_ = std::move(tapes);
        background_.reset();
        scene_layers_.clear();
        interview_.reset();
        scene_sequence_.reset();
        office_.reset();
        history_ = {};
        closing_.reset();
        verdict_.reset();
        trial_entered_ = false;
        office_open_ = false;
        selection_ = scroll_ = 0;
        browsing_tapes_ = false;
        browsing_ = !movies_.empty();
        status_ = movies_.empty() ? "The disc has no QuickTime movies." : "Select a movie to play.";
        for (const auto& disc : media_) {
            std::clog << disc->image.volume_label() << " | " << disc->movies.size() << " QuickTime movies\n";
        }
    }

    cue::Artwork make_art(const mohawk::Bitmap& bitmap, const mohawk::IndexedPalette& palette,
                          cue::ArtKind kind = cue::ArtKind::scene)
    {
        cue::VideoFrame frame{bitmap.width, bitmap.height, 0, {}};
        auto& rgba = frame.rgba;
        rgba.reserve(bitmap.pixels.size()*4);
        const bool transparent_zero = kind == cue::ArtKind::overlay;
        for (const int index : bitmap.pixels) {
            if (transparent_zero && index == 0) {
                rgba.insert(rgba.end(), 4, 0);
                continue;
            }
            if (!palette[index]) throw std::runtime_error("The palette is missing a scene color");
            const auto& rgb = *palette[index];
            rgba.insert(rgba.end(), {rgb[0], rgb[1], rgb[2], 255});
        }
        const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
            SDL_CreateSurfaceFrom(bitmap.width, bitmap.height, SDL_PIXELFORMAT_RGBA32, rgba.data(), bitmap.width * 4), SDL_DestroySurface);
        check(surface != nullptr, "Could not create the scene bitmap");
        Texture texture(SDL_CreateTextureFromSurface(renderer_.get(), surface.get()), SDL_DestroyTexture);
        check(texture != nullptr, "Could not upload the scene bitmap");
        if (transparent_zero) check(SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND), "Could not blend the scene bitmap");
        return {std::move(texture), std::move(frame), kind};
    }

    cue::Artwork read_art(disc::Image& image, std::string_view archive_path, mohawk::StillAsset art,
                          cue::ArtKind kind = cue::ArtKind::scene)
    {
        mohawk::Archive archive(image.open_file(archive_path));
        mohawk::IndexedPalette palette{};
        mohawk::apply_palette(palette, archive.read("tPAL", art.palette));
        return make_art(mohawk::decode_bitmap(archive.read("tBMP", art.bitmap)), palette, kind);
    }

    void load_scene(disc::Image& image, const Scene& scene, bool allow_clipping = false)
    {
        auto texture = read_art(image, scene.archive, {scene.bitmap, scene.palette});
        const auto& aperture = scene.aperture;
        const SDL_Rect canvas{0, 0, texture->w, texture->h};
        const bool visible = allow_clipping ? SDL_HasRectIntersection(&aperture, &canvas)
            : within_canvas(aperture, canvas.w, canvas.h);
        if (!visible) {
            throw std::runtime_error("The movie opening is outside the scene bitmap");
        }
        background_ = std::move(texture);
        aperture_ = aperture;
    }

    void prepare_movie(std::string path, bool quiet, std::optional<mohawk::MovieAsset> composition)
    {
        auto [source, file] = open_disc_file(path);
        auto movie = std::make_unique<cue::Movie>(std::move(file));
        auto lookup = path;
        std::ranges::replace(lookup, '\\', '/');
        std::ranges::transform(lookup, lookup.begin(), [](unsigned char value) { return static_cast<char>(std::toupper(value)); });
        const auto tape = source.tapes.find(lookup);
        const auto* backdrop = composition ? &*composition : (tape == source.tapes.end() ? nullptr : &tape->second);
        if (scene_override_ && !office_open_ && !interview_) {
            load_scene(source.image, *scene_override_);
        } else if (!raw_ && backdrop) {
            const auto [w, h] = movie->video_size();
            load_scene(source.image, {source.graphics, backdrop->background.bitmap, backdrop->background.palette,
                {backdrop->x, backdrop->y, w, h}}, true);
        } else {
            background_.reset();
        }
        scene_layers_.clear();
        clear_movie();
        movie_ = std::move(movie);
        // A tape is an independent picture inside a television. Other
        // matching apertures often include part of the surrounding room.
        movie_over_scene_ = background_ && tape == source.tapes.end();
        // Keep the same restoration path for paused and queued frames.
        movie_kind_ = cue::movie_kind(lookup);
        // A slow external disc can stall the renderer while the soundtrack
        // continues. Preload short interviews as well as scenery before
        // the clock starts. Movie::preload leaves clips over 8 MiB streaming.
        if (!quiet && video_filter_.mode() == cue::VideoMode::remastered)
            movie_->preload();
        movie_path_ = std::move(path);
        movie_composition_ = std::move(composition);
        browsing_ = false;
        status_.clear();
        if (!quiet && movie_->has_audio() && SDL_WasInit(SDL_INIT_AUDIO)) {
            const SDL_AudioSpec format{SDL_AUDIO_F32, cue::audio_channels, cue::audio_rate};
            audio_.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr));
        }
        if (!quiet && movie_->has_audio() && !audio_) {
            status_ = "Audio output unavailable";
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "%s", SDL_GetError());
        }
        if (!quiet) {
            fill();
            // A movie opened during advance_scene can be drawn before the
            // next playback tick. Present its time-zero frame immediately.
            present_frames(0);
        }
    }

public:
    void open_movie(std::string path, bool quiet = false, std::optional<mohawk::MovieAsset> composition = std::nullopt)
    {
        prepare_movie(std::move(path), quiet, std::move(composition));
        if (!quiet) set_playing(true);
    }

    void preview_asset(AssetReference reference, bool quiet)
    {
        auto* disc = find_disc(media_, reference.disc);
        if (!disc) throw std::runtime_error("Open the requested ASET disc");
        SceneSequence preview{SceneDestination::asset_preview};
        append_asset(preview, *disc, reference.id);
        if (preview.cues.empty()) throw std::runtime_error("The ASET has no scene cues");
        close_office_preview();
        office_open_ = browsing_ = false;
        scene_sequence_.emplace(std::move(preview));
        show_scene_cue(quiet);
    }

    void snapshot(double at, const std::string& path)
    {
        if (movie_) {
            std::optional<cue::VideoFrame> selected;
            while (frames_.empty() || frames_.front().seconds <= at) {
                if (frames_.empty()) {
                    if (end_) break;
                    samples_.clear();
                    end_ = !movie_->advance(frames_, samples_);
                    continue;
                }
                selected = std::move(frames_.front());
                frames_.pop_front();
            }
            if (selected) upload(std::move(*selected));
            else if (!texture_ && !frames_.empty()) upload(frames_.front());
            if (!texture_) throw std::runtime_error("The movie contains no video frames");
        } else if (!office_open_ && !interview_ && !scene_sequence_ && !on_verdict_screen()) {
            throw std::runtime_error("Open a case or select a movie before capturing a frame");
        }
        render();
        const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels(
            SDL_RenderReadPixels(renderer_.get(), nullptr), SDL_DestroySurface);
        check(pixels && SDL_SaveBMP(pixels.get(), path.c_str()), "Could not save the playback frame");
        if (movie_) {
            std::cout << movie_path_ << " | " << texture_->w << 'x' << texture_->h << " | " << shown_time_ << "s | "
                      << movie_->bytes_read() << " bytes read from the disc image\n";
        }
    }

    // Keep polling input while a filtered frame is ready. If preparation
    // can start now, spend this tick doing it instead of sleeping for 8 ms.
    // A due frame gets the same treatment after a long GPU or display tick.
    int event_wait_ms() const
    {
        if (!playing_) return 50;
        if (!movie_ || !video_filter_.neural() || playing_question_prompt()) return 8;
        if (frames_.empty()) return end_ ? 8 : 0;
        const double until = frames_.front().seconds - (playhead() - video_delay_);
        if (until <= 0. || (prepared_frame_.rgba.empty() && until <= preparation_window)) return 0;
        return int(std::ceil(std::min(until, .008)*1000.));
    }

    void run()
    {
        while (running_) {
            SDL_Event event;
            if (SDL_WaitEventTimeout(&event, event_wait_ms())) {
                handle(event);
                while (SDL_PollEvent(&event)) handle(event);
            }
            finish_selection();
            try {
                if (!panel_pause_) {
                    if (office_ && office_->scroll_press) poll_document(SDL_GetTicks());
                    if (title_ && story_visible() && menu_ < 0) poll_title(SDL_GetTicks());
                    if (playing_) playback();
                    else if (story_visible() && !story_playing() && !movie_ && music_) queue_scene_music();
                }
            } catch (const std::exception& error) {
                if (story_playing()) cancel_story_reel();
                else if (showing_asset_preview()) close_asset_preview();
                else if (showing_trial_opening()) close_office_preview();
                else if (showing_verdict()) show_trial_result();
                else if (interview_) cancel_interview_turn();
                else if (office_open_) close_office_preview();
                else clear_movie();
                report(error);
            }
            render();
            check(SDL_RenderPresent(renderer_.get()), "Could not present the playback window");
        }
    }

    void resume_case()
    {
        load_case(case_save_path());
    }

private:
    void load_case(const fs::path& path, const cue::DiscPaths& choices = {})
    {
        auto state = checkpoint::load(path);
        auto discs = reopen_case_discs(state, choices);
        if (pending_) {
            pending_->case_path = path;
            return;
        }
        if (discs.empty()) throw std::runtime_error("The saved game needs Disc 1");
        restore_case(std::move(state), std::move(discs));
        remember_case(path);
    }

    void restore_case(checkpoint::Case state, DiscSet discs)
    {
        auto* office_disc = find_disc(discs, 1);
        std::optional<OfficeDesk> office;
        if (office_disc) office.emplace(read_office(*office_disc));
        validate_history(state.history, discs, office);
        if (state.play) {
            if (!office) throw std::runtime_error("The saved game needs Disc 1");
            const auto& position = std::get<checkpoint::OfficePosition>(state.position);
            restore_office_position(*office, *office_disc, position);
            auto screen = read_story(*office_disc);
            screen.game.replay(state.play->commands, state.play->legacy);
            if (screen.game.in_court() != state.trial_entered ||
                (screen.game.phase != story::Phase::office && (!find_disc(discs, 2) ||
                 position.shelf != OfficeShelf::witnesses || position.collection))) {
                throw std::runtime_error("Saved trial phase does not match the supplied discs");
            }
            if (state.play->topic && screen.game.choices(state.play->topic).empty()) {
                throw std::runtime_error("The saved topic has no questions at this point");
            }
            screen.topic = state.play->topic;
            screen.list = state.play->list_witnesses;
            replace_discs(std::move(discs));
            story_.emplace(std::move(screen));
            office_.emplace(std::move(*office));
            office_open_ = true;
            browsing_ = false;
            if (office_->document) scroll_document(position.document_y);
            history_ = std::move(state.history);
            if (story_->game.phase == story::Phase::result && !story_->game.directed_acquittal)
                show_title();
            restore_story_art();
            restore_story_music();
            status_ = "Case resumed";
            log_story();
            remember_discs();
            // Only a fully validated history counts. Do not replay old notices.
            if (!snapshot_mode_) achievements_.record(story_->game.achievements);
            return;
        }

        std::optional<InterviewDesk> interview;
        std::optional<TrialResult> verdict;
        bool closing = false;
        int row = 0;
        int document_y = 0;
        if (const auto* office_position = std::get_if<checkpoint::OfficePosition>(&state.position)) {
            if (!office) throw std::runtime_error("The saved office requires Disc 1");
            restore_office_position(*office, *office_disc, *office_position);
            row = office_position->row;
            document_y = office_position->document_y;
        } else if (const auto* interview_position = std::get_if<checkpoint::InterviewPosition>(&state.position)) {
            auto* disc = find_disc(discs, interview_position->disc);
            if (!disc) throw std::runtime_error("The saved interview disc is missing");
            interview.emplace(read_interviews(*disc));
            restore_interview_position(*interview, *interview_position, state.history);
            closing = interview_position->closing;
            row = interview_position->row;
        } else {
            const auto position = std::get<checkpoint::VerdictPosition>(state.position);
            if (!office_disc || !find_disc(discs, 2)) throw std::runtime_error("The verdict requires both game discs");
            mohawk::Archive shared(office_disc->image.open_file(office_disc->shared));
            const auto roster = mohawk::read_interview_witnesses(shared, mohawk::InterviewLocation::courtroom);
            const auto score = courtroom::score_case(state.history, roster);
            const auto expected = select_verdict(*office_disc, score);
            if (!score.can_submit() || expected.homicide_asset != position.homicide_asset || expected.theft_asset != position.theft_asset) {
                throw std::runtime_error("The saved verdict does not match this case record");
            }
            verdict.emplace(TrialResult{position, score});
        }

        replace_discs(std::move(discs));
        office_ = std::move(office);
        interview_ = std::move(interview);
        verdict_ = std::move(verdict);
        history_ = std::move(state.history);
        trial_entered_ = state.trial_entered;
        office_open_ = office_.has_value() && !verdict_;
        browsing_ = false;
        const auto rows = interview_ ? interview_->rows() : (office_open_ ? office_->rows() : 0);
        const auto visible = interview_ ? visible_interview_rows : visible_office_rows;
        selection_ = std::min(row, std::max(0, rows - 1));
        scroll_ = std::max(0, selection_ - visible + 1);
        if (office_ && office_->document) scroll_document(static_cast<float>(document_y));
        status_ = interview_ && interview_->followup == 0 ? "Case resumed | Topic complete" : "Case resumed";
        std::clog << "Case resumed | " << history_.answers.size() << " completed answers | " << history_.documents.size()
                  << " documents | " << history_.recordings.size() << " recordings\n";
        if (interview_ && interview_->followup) {
            std::clog << "Resumed questions | QSET:" << *interview_->followup << " | " << interview_->questions.size() << " choices\n";
        }
        if (closing) open_case_review();
        if (verdict_) {
            std::clog << "Verdict resumed | grand theft ASET:" << verdict_->position.theft_asset
                      << " | murder ASET:" << verdict_->position.homicide_asset << " | score " << verdict_->score.total()
                      << " | " << (verdict_->position.viewed ? "viewed" : "ready") << '\n';
        }
        remember_discs();
    }

    fs::path case_save_path() const
    {
        if (!case_file_.empty()) return case_file_;
        if (last_case_.empty()) throw std::runtime_error("Could not locate the last saved case");
        return last_case_;
    }

    void remember_case(const fs::path& path)
    {
        if (!case_file_.empty() || snapshot_mode_ || last_case_ == path) return;
        last_case_ = path;
        if (settings_file_.empty()) return;
        try {
            const auto file = settings_file_.parent_path() / "last-case.txt";
            const auto name = path.u8string();
            if (name.find_first_of(u8"\r\n") != name.npos) return;
            const storage::SaveStage stage(file);
            const auto temporary = stage.directory / "save";
            std::ofstream output(temporary, std::ios::binary);
            output << std::string(name.begin(), name.end()) << '\n';
            output.close();
            if (!output) throw std::runtime_error("Could not write the last case path");
            fs::rename(temporary, file);
        } catch (const std::exception& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not remember the last case: %s", error.what());
        }
    }

    void save_case(const fs::path& path)
    {
        checkpoint::Case state;
        for (const auto& disc : media_) {
            if (!disc->number) throw std::runtime_error("This disc has no case data");
            // Setting up both discs should not make an office save depend on Disc 2.
            if (disc->number == 2 && story_ &&
                (story_->next ? *story_->next : story_->game).phase == story::Phase::office) continue;
            auto shared = disc->archive_digest(disc->shared);
            if (state.shared_digest.empty()) state.shared_digest = std::move(shared);
            else if (state.shared_digest != shared) throw std::runtime_error("The discs contain different case data");
            state.discs.push_back({disc->number, disc->archive_digest(disc->assets), disc->source});
        }

        state.trial_entered = trial_entered_;
        if (story_) {
            const auto& desk = *office_;
            const auto collection = desk.collection ? desk.collections().at(*desk.collection).id : std::uint16_t{0};
            state.position = checkpoint::OfficePosition{desk.shelf, collection, desk.document_id,
                static_cast<std::uint16_t>(std::lround(desk.document_y)), 0};
            const auto& selected = story_->next ? *story_->next : story_->game;
            auto topic = story_->topic;
            bool list = story_->list;
            if (story_->next) next_story_controls(selected, topic, list);
            state.play = checkpoint::DiscPlay{selected.commands, topic, list};
            state.trial_entered = selected.in_court();
        } else if (verdict_) {
            state.position = verdict_->position;
        } else if (interview_) {
            const std::uint16_t disc = interview_->location == mohawk::InterviewLocation::courtroom ? 2 : 1;
            checkpoint::InterviewPosition position{disc};
            if (interview_->witness) {
                const auto& witness = interview_->witnesses[*interview_->witness];
                position.witness = witness.id;
                if (interview_->topic) position.topic = witness.topics[*interview_->topic].id;
            }
            position.followup = interview_->followup;
            position.row = static_cast<std::uint16_t>(selection_);
            position.closing = closing_.has_value();
            state.position = position;
        } else {
            const auto collection = office_->collection ? office_->collections()[*office_->collection].id : std::uint16_t{0};
            const auto selected = office_open_ ? static_cast<std::uint16_t>(selection_) : std::uint16_t{0};
            state.position = checkpoint::OfficePosition{office_->shelf, collection, office_->document_id,
                static_cast<std::uint16_t>(std::lround(office_->document_y)), selected};
        }
        state.history = history_;
        checkpoint::save(path, state);
        remember_case(path);
        status_ = "Case saved";
        if (state.play) std::clog << "Disc case saved | " << state.play->commands.size() << " actions\n";
        else std::clog << "Case saved | " << state.history.answers.size() << " completed answers | " << state.history.documents.size()
                       << " documents | " << state.history.recordings.size() << " recordings\n";
    }

    DiscSet reopen_case_discs(const checkpoint::Case& state, const cue::DiscPaths& choices)
    {
        DiscSet discs;
        for (const auto& stored : state.discs) {
            const auto* current = find_disc(media_, stored.number);
            // Older office saves could list both discs even before Go to trial.
            // Prediction and opening already need Disc 2, before trial_entered is set.
            if (!current && stored.number == 2 && state.play &&
                std::ranges::find(state.play->commands, story::trial) == state.play->commands.end()) continue;
            const auto& picked = stored.number == 1 ? choices.first : choices.second;
            const auto& saved = stored.number == 1 ? disc_paths_.first : disc_paths_.second;
            std::set<fs::path> attempted;
            const auto try_path = [&](const fs::path& path) {
                if (path.empty() || !attempted.insert(path).second) return false;
                try {
                    auto disc = std::make_unique<DiscMedia>(path);
                    if (disc->number != stored.number || disc->archive_digest(disc->shared) != state.shared_digest ||
                        disc->archive_digest(disc->assets) != stored.asset_digest) return false;
                    discs.push_back(std::move(disc));
                    return true;
                } catch (const std::exception&) {
                    return false;
                }
            };
            if (try_path(picked) || (current && try_path(current->source))) continue;
            if (!current && (try_path(saved) || try_path(stored.path))) continue;
            if (!current) {
                const auto& other = !discs.empty() ? discs.front()->source :
                    (stored.number == 1 ? disc_paths_.second : disc_paths_.first);
                if (!other.empty() && std::ranges::any_of(cue::neighboring_discs(other, stored.number), try_path)) continue;
            }
            if (snapshot_mode_)
                throw std::runtime_error("Disc " + std::to_string(stored.number) + " does not match the case save");
            choose_disc(FileSelection::resume_disc, stored.number, choices, !picked.empty());
            return {};
        }
        for (const auto& current : media_) {
            if (current->number && !find_disc(discs, current->number) && current->archive_digest(current->shared) == state.shared_digest) {
                auto disc = std::make_unique<DiscMedia>(current->source);
                if (disc->number == current->number && disc->archive_digest(disc->shared) == state.shared_digest) {
                    discs.push_back(std::move(disc));
                }
            }
        }
        return discs;
    }

    void validate_history(const checkpoint::History& history, const DiscSet& discs, const std::optional<OfficeDesk>& office)
    {
        if ((!history.documents.empty() || !history.recordings.empty()) && !office) {
            throw std::runtime_error("The saved evidence requires Disc 1");
        }
        for (const auto id : history.documents) {
            if (std::ranges::none_of(office->catalog.documents, [id](const auto& doc) { return doc.artwork.bitmap == id; })) {
                throw std::runtime_error("The saved document is missing from Disc 1");
            }
        }
        for (const auto& path : history.recordings) {
            const auto lists_clip = [&](const auto& list) {
                return std::ranges::any_of(list, [&](const auto& collection) {
                    return std::ranges::any_of(collection.clips, [&](const auto& clip) { return clip.path == path; });
                });
            };
            if (!lists_clip(office->catalog.witnesses) && !lists_clip(office->catalog.tapes)) {
                throw std::runtime_error("The saved recording is missing from Disc 1");
            }
        }
        if (history.answers.empty()) return;
        mohawk::Archive shared(discs.front()->image.open_file(discs.front()->shared));
        const auto witnesses = std::array{mohawk::read_interview_witnesses(shared, mohawk::InterviewLocation::office),
            mohawk::read_interview_witnesses(shared, mohawk::InterviewLocation::courtroom)};
        std::map<std::pair<std::uint16_t, std::uint16_t>, std::set<std::uint16_t>> topic_questions;
        for (const auto& answer : history.answers) {
            const auto& roster = witnesses[answer.disc - 1];
            const auto witness = std::ranges::find(roster, answer.witness, &mohawk::InterviewWitness::id);
            if (!find_disc(discs, answer.disc) || witness == roster.end()) {
                throw std::runtime_error("The save references an unavailable interview answer");
            }
            const auto topic = std::ranges::find(witness->topics, answer.topic, &mohawk::InterviewTopic::id);
            if (topic == witness->topics.end()) throw std::runtime_error("The saved witness has no matching topic");
            auto [entry, added] = topic_questions.try_emplace(std::pair{answer.disc, answer.topic});
            if (added) {
                std::set<std::uint16_t> visited_sets;
                auto pending_sets = topic->question_sets;
                while (!pending_sets.empty()) {
                    const auto id = pending_sets.back();
                    pending_sets.pop_back();
                    if (!visited_sets.insert(id).second) continue;
                    for (const auto& question : mohawk::read_interview_questions(shared, id)) {
                        entry->second.insert(question.id);
                        if (question.followup) pending_sets.push_back(question.followup);
                    }
                }
            }
            if (!entry->second.contains(answer.question)) throw std::runtime_error("The saved question does not belong to this topic");
        }
    }

    void restore_office_position(OfficeDesk& office, DiscMedia& disc, const checkpoint::OfficePosition& position)
    {
        office.shelf = position.shelf;
        if (position.collection) {
            if (office.shelf == OfficeShelf::documents) throw std::runtime_error("Invalid saved office collection");
            const auto& collections = office.collections();
            const auto collection = std::ranges::find(collections, position.collection, &mohawk::OfficeCollection::id);
            if (collection == collections.end()) throw std::runtime_error("The saved office collection is missing");
            office.collection = static_cast<int>(collection - collections.begin());
        }
        if (position.document) {
            if (office.shelf != OfficeShelf::documents) throw std::runtime_error("Invalid saved document location");
            const auto& documents = office.catalog.documents;
            const auto document = std::ranges::find_if(documents, [&](const auto& entry) {
                return entry.artwork.bitmap == position.document;
            });
            if (document == documents.end()) throw std::runtime_error("The saved document is missing");
            office.document = read_art(disc.image, disc.graphics, document->artwork, cue::ArtKind::evidence);
            office.document_id = document->artwork.bitmap;
            office.detail = document->title;
        }
    }

    void restore_interview_position(InterviewDesk& interview, const checkpoint::InterviewPosition& position, const checkpoint::History& history)
    {
        if (!position.witness) return;
        const auto witness = std::ranges::find(interview.witnesses, position.witness, &mohawk::InterviewWitness::id);
        if (witness == interview.witnesses.end()) throw std::runtime_error("The saved witness is missing");
        interview.witness = static_cast<int>(witness - interview.witnesses.begin());
        if (!position.topic) return;
        const auto topic = std::ranges::find(witness->topics, position.topic, &mohawk::InterviewTopic::id);
        if (topic == witness->topics.end()) throw std::runtime_error("The saved topic is missing");
        interview.topic = static_cast<int>(topic - witness->topics.begin());
        if (!position.followup) {
            interview.questions = read_starting_questions(interview.shared, *topic);
            return;
        }
        const auto last = std::find_if(history.answers.rbegin(), history.answers.rend(), [&](const checkpoint::Answer& item) {
            return item.disc == position.disc && item.witness == position.witness && item.topic == position.topic;
        });
        if (last == history.answers.rend() || mohawk::read_interview_question(interview.shared, last->question).followup != *position.followup) {
            throw std::runtime_error("The saved question set does not follow the completed answer");
        }
        interview.followup = position.followup;
        interview.questions = mohawk::read_interview_questions(interview.shared, *position.followup);
    }

    std::pair<DiscMedia&, disc::File> open_disc_file(std::string_view path)
    {
        if (media_.empty()) throw std::runtime_error("Open a CUE sheet or ISO image first");
        auto& primary = *media_.front();
        try {
            return {primary, primary.image.open_file(path)};
        } catch (const std::runtime_error&) {
            if (media_.size() == 1) throw;
            auto& other = *media_.back();
            return {other, other.image.open_file(path)};
        }
    }

    OfficeDesk read_office(DiscMedia& disc)
    {
        mohawk::Archive assets(disc.image.open_file(disc.assets));
        mohawk::Archive shared(disc.image.open_file(disc.shared));
        auto catalog = mohawk::read_office_catalog(assets, shared, disc.movies);
        auto artwork = read_art(disc.image, disc.graphics, catalog.artwork);
        return {std::move(catalog), std::move(artwork)};
    }

    bool story_visible() const { return story_ && office_open_ && !browsing_; }
    bool story_playing() const { return scene_sequence_ && scene_sequence_->destination == SceneDestination::disc_story; }

    story::Screen read_story(DiscMedia& first)
    {
        auto data = std::make_shared<story::Data>(first.image);
        std::clog << "Disc profile | " << data->sets.size() << " sets | " << data->questions.size()
                  << " questions | initial score " << data->profile.initial << '\n';
        return story::Screen(renderer_.get(), artwork_, first.image, std::move(data));
    }

    void start_story(bool title)
    {
        auto* disc = find_disc(media_, 1);
        if (!disc) throw std::runtime_error("Select Disc 1 to start a case");
        auto screen = read_story(*disc);
        show_office();
        achievement_notice_.clear();
        story_.emplace(std::move(screen));
        history_ = {};
        trial_entered_ = false;
        verdict_.reset();
        tapes_left_.clear();
        title_ = false;
        reel_mode_ = ReelMode::idle;
        story_art_.reset();
        story_layers_.clear();
        if (title) play_story({{1, 10}, {1, 20}, {1, 30}}, ReelMode::logos);
        else restore_story_music();
    }

    void show_title()
    {
        title_ = true;
        title_deadline_ = SDL_GetTicks() + story_->game.data->profile.title_ms;
    }

    void poll_title(Uint64 now)
    {
        if (title_ && now >= title_deadline_ && !story_playing())
            play_story({{1, 40}, {1, 60}}, ReelMode::attract);
    }

    story::Id office_theme()
    {
        if (music_ && music_->resource >= 1103 && music_->resource <= 1107) return music_->resource;
        const auto track = story_->next_office_track;
        story_->next_office_track = track == 1108 ? 1103 : track+1;
        return track;
    }

    void restore_story_music()
    {
        using story::Phase;
        if (snapshot_mode_ || !SDL_WasInit(SDL_INIT_AUDIO)) return;
        const auto& game = story_->game;
        const auto& p = game.data->profile;
        story::Id track = 0;
        if (title_ || (game.phase == Phase::result && !game.directed_acquittal)) track = 1304;
        else if (game.phase == Phase::office) {
            if (game.active >= 0) track = p.interview_music.at(game.active);
            else if (office_->shelf != OfficeShelf::tapes || !office_->collection) track = office_theme();
        } else if (game.phase == Phase::prediction) track = 1102;
        else if (game.phase == Phase::opening) track = 1300;
        else if (game.phase == Phase::call) track = 1201;
        else if (game.active >= 0) track = p.testimony_music.at(game.active);

        if (game.active == 0 && !game.ruby_answers.empty()) {
            const int number = game.in_court() ? 2 : 1;
            auto& disc = *find_disc(media_, number);
            mohawk::Archive assets(disc.image.open_file(disc.assets));
            for (auto it = game.ruby_answers.rbegin(); it != game.ruby_answers.rend(); ++it) {
                const auto steps = mohawk::read_scene_sequence(assets.read("ASET", *it));
                if (steps.empty() || !steps.front().music_variant) continue;
                track = p.answer_music[number-1].at(steps.front().music_variant-1);
                break;
            }
        }
        if (!track) {
            stop_scene_music();
            return;
        }
        if (!music_ || music_->resource != track)
            set_scene_music(*find_disc(media_, game.in_court() ? 2 : 1), track, false);
        if (music_) check(SDL_ResumeAudioStreamDevice(music_->output.get()), "Could not resume case music");
    }

    void place_story_art(DiscMedia& disc, story::Id bitmap, story::Id palette, int x, int y)
    {
        auto texture = read_art(disc.image, disc.graphics, {bitmap, palette});
        const SDL_Rect rect{x, y, texture->w, texture->h};
        story_layers_.push_back({std::move(texture), rect, false});
    }

    void show_prompt_pose(SceneSequence& sequence)
    {
        sequence.cutaway_at.reset();
        const auto& cue = sequence.cues.at(sequence.current+1);
        auto& disc = *find_disc(media_, cue.disc);
        const auto& backdrop = cue.step.layers.front();
        // Only replace the picture. The prompt still owns the audio and clock.
        texture_.reset();
        original_frame_ = {};
        prepared_frame_.rgba.clear();
        background_.reset();
        scene_layers_.clear();
        story_layers_.clear();
        place_story_art(disc, backdrop.artwork.bitmap, backdrop.artwork.palette,
                        backdrop.x + backdrop.shift, backdrop.y + 4);
        if (const auto& m = cue.step.movie; m && m->poster)
            place_story_art(disc, m->poster, backdrop.artwork.palette, m->x + backdrop.shift, m->y + 4);
    }

    void restore_story_art()
    {
        using story::Phase;
        const auto& game = story_->game;
        const auto& profile = game.data->profile;
        story_art_.reset();
        story_layers_.clear();
        if (title_) {
            if (game.phase == Phase::result) return; // SHARED:11100 is already resident.
            auto& disc = *find_disc(media_, 1);
            story_art_ = read_art(disc.image, disc.graphics, {profile.title.background, profile.title.palette},
                                  cue::ArtKind::title);
            return;
        }
        if (office_->document) return;
        // The executable stores the idle/backdrop pair separately from the
        // movie aperture. These positions are relative to the 640x480 playfield.
        const auto place = [&](int number, const story::Portrait& p) {
            auto& disc = *find_disc(media_, number);
            const auto layer = [&](story::Id bitmap, int x, int y) {
                place_story_art(disc, bitmap, p.palette, x+p.shift, y);
            };
            if (p.foreground) {
                layer(p.background, 0, 4);
                layer(p.foreground, p.x, p.y);
            } else layer(p.background, p.x, p.y);
        };
        if (game.phase == Phase::office) {
            if (!story_->list && game.active >= 0 && office_->shelf == OfficeShelf::witnesses) {
                place(1, profile.interviews.at(game.active));
            } else if (office_->shelf == OfficeShelf::tapes && office_->collection) {
                place(1, profile.tapes.at(office_->collections().at(*office_->collection).id));
            }
        } else if (game.phase == Phase::prediction) {
            place(1, profile.prediction);
        } else if (game.phase == Phase::opening) {
            place(1, profile.statement);
        } else if (game.phase == Phase::call) {
            place(2, profile.courtroom);
        } else if (game.phase == Phase::result) {
            if (game.directed_acquittal) place(2, {0, 4, 0, 1003, 1003, 4});
        } else place(2, profile.testimony.at(game.active));
    }

    void log_story() const
    {
        const auto& g = story_->game;
        std::clog << "Disc case | phase " << int(g.phase) << " | witness " << g.active
                  << " | score " << g.score;
        if (!g.commands.empty()) std::clog << " | action " << g.commands.back();
        if (g.last_reply) std::clog << " | last ANSW:" << g.last_reply;
        if (g.directed_acquittal) {
            std::clog << " | directed acquittal";
        } else if (g.phase == story::Phase::result) {
            std::clog << " | theft ASET:" << g.theft_verdict << " | murder ASET:" << g.murder_verdict;
        }
        std::clog << '\n';
    }

    void cancel_story_reel()
    {
        clear_movie();
        stop_scene_music();
        scene_sequence_.reset();
        scene_layers_.clear();
        background_.reset();
        story_->next.reset();
        story_->previewing = 0;
        story_->reset_focus();
        reel_mode_ = ReelMode::idle;
        status_.clear();
        restore_story_art();
        restore_story_music();
    }

    void next_story_controls(const story::Game& next, story::Id& topic, bool& list) const
    {
        const bool changed = story_->game.active != next.active;
        if (changed || next.choices(topic).empty()) topic = 0;
        if (changed && (next.active == 3 || next.active == 5)) {
            for (auto t : next.data->witnesses[next.active].topics) {
                if (!next.choices(t).empty()) { topic = t; break; }
            }
        }
        list = next.active < 0 || (next.phase == story::Phase::office && !next.has_questions(next.active));
    }

    void finish_story_reel(bool skipped = false)
    {
        set_playing(false);
        const auto mode = std::exchange(reel_mode_, ReelMode::idle);
        if (mode == ReelMode::preview && !skipped) story_->heard.insert(story_->previewing);
        story_->previewing = 0;
        scene_sequence_.reset();
        // A speaker preview changes only the audio. Keep the picture the
        // player was looking at, including a held video frame after a reply.
        if ((skipped && mode != ReelMode::preview) || mode == ReelMode::intro || mode == ReelMode::credits) {
            clear_movie();
            background_.reset();
            scene_layers_.clear();
        } else {
            // Keep the final native video frame while the player chooses.
            audio_.reset();
            movie_.reset();
            prepared_frame_.rgba.clear();
            frames_.clear();
            movie_path_.clear();
        }
        status_.clear();
        if (mode == ReelMode::attract && !skipped) {
            play_story({{1, 10}, {1, 20}, {1, 30}}, ReelMode::logos);
            return;
        }
        if (mode == ReelMode::logos || mode == ReelMode::attract) show_title();
        if (mode == ReelMode::turn && story_->next) {
            next_story_controls(*story_->next, story_->topic, story_->list);
            story_->heard.clear();
            story_->game = std::move(*story_->next);
            story_->next.reset();
            const auto& g = story_->game;
            if (!snapshot_mode_) {
                achievement_notice_ = achievements_.record(g.achievements);
                // One notice per scene, with extra reading time for each name.
                if (!achievement_notice_.empty())
                    notice_until_ = SDL_GetTicks() + 2500 + 1000*achievement_notice_.size();
            }
            if (g.phase == story::Phase::result && !g.directed_acquittal) show_title();
            if ((story_->list && g.phase == story::Phase::office) || g.phase == story::Phase::prediction ||
                g.phase == story::Phase::opening || g.phase == story::Phase::result) {
                clear_movie();
                background_.reset();
                scene_layers_.clear();
            }
            log_story();
        }
        story_->reset_focus();
        if (mode != ReelMode::preview) restore_story_art();
        restore_story_music();
    }

    void interrupt_story_asset()
    {
        // 2:2e6e -> 4:0aef -> 4:177a stops the current asset, then calls
        // its continuation with the interruption flag. 9:08f7 already
        // applied the answer. 27:0aad updates topics on either exit.
        if (reel_mode_ != ReelMode::turn && reel_mode_ != ReelMode::replay) {
            finish_story_reel(true);
            return;
        }
        auto& seq = *scene_sequence_;
        std::size_t next = seq.current + 1;
        while (next < seq.cues.size() && !seq.cues[next].starts_asset) ++next;
        if (next == seq.cues.size()) {
            finish_story_reel(true);
            return;
        }
        set_playing(false);
        clear_movie();
        background_.reset();
        scene_layers_.clear();
        if (seq.suspended_music) {
            auto& disc = *find_disc(media_, seq.cues[seq.current].disc);
            set_scene_music(disc, std::exchange(seq.suspended_music, 0), false);
        }
        seq.current = next;
        seq.narration_end.reset();
        seq.media_start.reset();
        seq.cutaway_at.reset();
        status_.clear();
        story_->reset_focus();
        show_scene_cue();
    }

    void play_story(const story::Reel& reel, ReelMode mode, story::Id question = 0)
    {
        achievement_notice_.clear();
        SceneSequence seq{SceneDestination::disc_story};
        for (const auto& clip : reel) {
            const auto first_cue = seq.cues.size();
            auto* disc = find_disc(media_, clip.disc);
            if (!disc) throw std::runtime_error("The case needs the matching second disc");
            if (clip.prompt) {
                mohawk::SceneStep step;
                step.narration = clip.prompt;
                seq.cues.push_back({clip.disc, 0, std::move(step)});
            }
            if (clip.asset) {
                const auto first = seq.cues.size();
                append_asset(seq, *disc, clip.asset);
                auto& step = seq.cues[first].step;
                const auto& game = story_->next ? *story_->next : story_->game;
                if (step.music_variant) {
                    const auto& tracks = game.data->profile.answer_music.at(clip.disc-1);
                    seq.cues[first - (clip.prompt ? 1 : 0)].entry_music = tracks.at(step.music_variant-1);
                }
                if (!step.midi) step.midi = game.transition_music(clip.disc, clip.asset);
            }
            if (first_cue < seq.cues.size()) seq.cues[first_cue].starts_asset = true;
            // Only the first clip is the answer. A follow-up scene, such as a
            // witness leaving, should no longer carry the question on screen.
            if (question) {
                for (auto& cue : seq.cues) cue.question = question;
                question = 0;
            }
        }
        // Keep the witness visible while the prosecutor reads a question.
        if (seq.cues.empty() || seq.cues.front().asset != 0) {
            clear_movie();
            scene_layers_.clear();
            background_.reset();
        }
        // A question can take ownership of the speaker audio already
        // playing. Keep its clock so that the pose appears on the same beat.
        const bool continue_prompt = mode == ReelMode::turn && reel_mode_ == ReelMode::preview &&
            !seq.cues.empty() && !seq.cues.front().asset && scene_sequence_ &&
            seq.cues.front().step.narration == scene_sequence_->cues.front().step.narration;
        if (mode == ReelMode::turn) story_->previewing = 0;
        tapes_left_.clear();
        story_->reset_focus();
        status_.clear();
        title_ = false;
        reel_mode_ = mode;
        if (seq.cues.empty()) {
            finish_story_reel();
            return;
        }
        scene_sequence_.emplace(std::move(seq));
        show_scene_cue(false, continue_prompt);
    }

    void story_choice(story::Id command)
    {
        if (command == story::trial) {
            auto& first = *find_disc(media_, 1);
            if (!require_case_disc(first, 2, FileSelection::story_trial)) return;
            set_office_shelf(OfficeShelf::witnesses);
        }
        auto next = story_->game;
        auto reel = next.choose(command);
        if (story_->heard.contains(command) && !reel.empty()) reel.front().prompt = 0;
        story_->next.emplace(std::move(next));
        try {
            play_story(reel, ReelMode::turn, story_->game.data->questions.contains(command) ? command : 0);
        } catch (...) {
            cancel_story_reel();
            throw;
        }
    }

    void story_shelf(OfficeShelf shelf)
    {
        title_ = false;
        tapes_left_.clear();
        story_->confirm.reset();
        story_->resume_tape = false;
        story_->list = true;
        story_->topic = 0;
        story_->reset_focus();
        story_art_.reset();
        story_layers_.clear();
        set_office_shelf(shelf, story_->game.active < 0);
        if (story_->game.active >= 0) story_choice(story::leave);
        else restore_story_music();
    }

    void confirm_story(story::Action action)
    {
        if (!story_->confirm) story_->resume_tape = movie_ && playing_;
        story_->confirm = action;
        story_->reset_focus();
        set_playing(false);
    }

    void story_button(story::Button button)
    {
        using A = story::Action;
        // 27:0e4b preserves the playing tWAV for a click on its own text.
        // 27:09ed and 25:1d56 pass that state to 4:1344 for questions and predictions.
        const bool same_line = button.action == A::choose && story_->previewing == button.value &&
                               !story_->heard.contains(button.value);
        if (reel_mode_ == ReelMode::preview && button.action != A::skip && !same_line) finish_story_reel(true);
        const auto value = button.value;
        auto& screen = *story_;
        auto& g = screen.game;
        screen.reset_focus();
        status_.clear();
        switch (button.action) {
        case A::choose: story_choice(value); break;
        case A::topic: screen.topic = value; break;
        case A::witnesses: case A::office: story_shelf(OfficeShelf::witnesses); break;
        case A::tapes: story_shelf(OfficeShelf::tapes); break;
        case A::documents: story_shelf(OfficeShelf::documents); break;
        case A::collection: case A::document:
            // The widescreen case file allows switching collections directly.
            if (button.action == A::collection && office_->collection) set_office_shelf(OfficeShelf::tapes);
            tapes_left_.clear();
            open_office_row(value);
            if (button.action == A::collection) restore_story_art();
            restore_story_music();
            break;
        case A::tape: case A::play_all: {
            const auto& clips = office_->collections().at(office_->collection.value()).clips;
            const bool all = button.action == A::play_all;
            const auto start = all ? 0 : value;
            tapes_left_.clear();
            for (std::size_t i = start+1; i < clips.size(); ++i) {
                if (!all && clips[i].tape_asset != clips[start].tape_asset) break;
                tapes_left_.push_back(clips[i].path);
            }
            open_office_row(start);
            break;
        }
        case A::trial: case A::dismiss: case A::rest:
            if (button.action == A::dismiss && g.no_questions()) {
                story_choice(story::dismiss);
                break;
            }
            confirm_story(button.action);
            break;
        case A::cancel:
            screen.confirm.reset();
            if (std::exchange(screen.resume_tape, false) && movie_) set_playing(true);
            break;
        case A::confirm: {
            const auto choice = screen.confirm.value();
            screen.confirm.reset();
            screen.resume_tape = false;
            if (choice == A::new_case) { new_case(); break; }
            story_choice(choice == A::trial ? story::trial : choice == A::rest ? story::rest : story::dismiss);
            break;
        }
        case A::preview:
            screen.previewing = value;
            play_story({{static_cast<story::Id>(g.in_court() ? 2 : 1), 0, g.prompt(value)}}, ReelMode::preview);
            break;
        case A::intro:
            if (g.phase == story::Phase::result) new_case();
            play_story({{1, 40}, {1, 60}, {1, 250}}, ReelMode::intro);
            break;
        case A::results:
            title_ = false;
            restore_story_art();
            break;
        case A::skip: interrupt_story_asset(); break;
        case A::play_pause: action(Action::play_pause); break;
        case A::restart: action(Action::restart); break;
        case A::replay: play_story(g.ending, ReelMode::replay); break;
        case A::credits: {
            SceneSequence seq{SceneDestination::disc_story};
            for (int i = 0; i < 6; ++i) {
                mohawk::SceneStep step;
                step.milliseconds = g.data->profile.credits_ms;
                step.wait = mohawk::SceneWait::timer;
                seq.cues.push_back({1, static_cast<story::Id>(11200 + i), std::move(step)});
            }
            reel_mode_ = ReelMode::credits;
            scene_sequence_ = std::move(seq);
            show_scene_cue();
            break;
        }
        case A::new_case: action(Action::new_case); break;
        case A::resume: action(Action::resume_case); break;
        case A::quit: action(Action::quit); break;
        }
    }

    bool story_action(Action command)
    {
        using story::Phase;
        if (story_->confirm && (command == Action::play_pause || command == Action::restart)) return true;
        if (command == Action::browse || command == Action::browse_tapes) {
            if (story_playing()) finish_story_reel(true);
            tapes_left_.clear();
            return false;
        }
        if (command != Action::office && command != Action::interviews &&
            command != Action::courtroom && command != Action::new_case) return false;
        if (story_playing()) {
            status_ = "Finish or skip the scene first";
            return true;
        }
        const auto phase = story_->game.phase;
        if (!story_visible()) {
            clear_movie();
            background_.reset();
            browsing_ = false;
            office_open_ = true;
            restore_story_art();
            restore_story_music();
        }
        if (command == Action::new_case) {
            if (title_ || phase == Phase::result) new_case();
            else confirm_story(story::Action::new_case);
        } else if (phase == Phase::office) {
            if (command == Action::courtroom) {
                if (title_ || office_->document) story_shelf(OfficeShelf::witnesses);
                confirm_story(story::Action::trial);
            }
            else story_shelf(OfficeShelf::witnesses);
        } else {
            status_ = "Case in progress";
        }
        return true;
    }

    bool active_tape() const
    {
        return story_visible() && !story_playing() && !story_->confirm &&
            office_->shelf == OfficeShelf::tapes && office_->collection && !movie_finished();
    }

    void interrupt_tape()
    {
        // 30:068d cancels Play All before handling a new selection. Only
        // natural completion (30:0df9) can advance to the following clip.
        tapes_left_.clear();
        close_office_preview();
        story_->reset_focus();
    }

    void story_key(SDL_Keycode key)
    {
        using A = story::Action;
        auto& screen = *story_;
        if (key == SDLK_SPACE) { action(Action::play_pause); return; }
        if (key == SDLK_R) { action(Action::restart); return; }
        if (key == SDLK_F11) { action(Action::fullscreen); return; }
        if (story_playing() && !(screen.previewing &&
            (key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT ||
             key == SDLK_TAB || key == SDLK_RETURN))) {
            if (key == SDLK_ESCAPE || key == SDLK_RETURN) interrupt_story_asset();
            else if (key == SDLK_S) finish_story_reel(true);
            return;
        }
        if (title_ && key == SDLK_S) { story_button({{}, A::intro, 0}); return; }
        if (title_ && key == SDLK_L) { action(Action::resume_case); return; }
        if (title_ && key == SDLK_Q) { action(Action::quit); return; }
        if (key == SDLK_ESCAPE) {
            if (screen.confirm) story_button({{}, A::cancel, 0});
            else if (active_tape()) interrupt_tape();
            else if (screen.game.phase == story::Phase::result && !screen.game.directed_acquittal) {
                if (title_) story_button({{}, A::results, 0});
                else show_title();
            }
            else if (title_) story_shelf(OfficeShelf::witnesses);
            else if (screen.topic) screen.topic = 0;
            else if (screen.game.phase == story::Phase::office) story_shelf(office_->shelf);
            screen.reset_focus();
            return;
        }
        if (office_->document && !screen.confirm && document_key(key)) {
            const auto bar = document_bar();
            if (key == SDLK_HOME || key == SDLK_END) office_->document_y = key == SDLK_HOME ? 0 : bar.limit;
            else move_in_view(key == SDLK_UP || key == SDLK_PAGEUP ? -1 : 1, key == SDLK_PAGEUP || key == SDLK_PAGEDOWN);
            return;
        }
        if (key == SDLK_UP || key == SDLK_LEFT) screen.move(-1);
        else if (key == SDLK_DOWN || key == SDLK_RIGHT || key == SDLK_TAB) screen.move(1);
        else if (key == SDLK_RETURN && !screen.buttons.empty()) {
            const auto i = screen.focus < 0 ? 0 : screen.focus;
            story_button(screen.buttons.at(i));
        } else if (!screen.confirm) {
            if (key == SDLK_M) action(Action::browse);
            if (key == SDLK_F2 || key == SDLK_F3) action(Action::office);
            if (key == SDLK_F4) action(Action::courtroom);
            if (screen.game.phase == story::Phase::office) {
                if (key == SDLK_1 || key == SDLK_W) story_shelf(OfficeShelf::witnesses);
                if (key == SDLK_2 || key == SDLK_T) story_shelf(OfficeShelf::tapes);
                if (key == SDLK_3 || key == SDLK_D) story_shelf(OfficeShelf::documents);
                if (key == SDLK_G) action(Action::courtroom);
            } else if (screen.game.phase == story::Phase::result && key == SDLK_N) {
                new_case();
            } else if (key == SDLK_C) {
                if (screen.game.phase == story::Phase::call && screen.game.regular_called()) story_button({{}, A::rest, 0});
                if (screen.game.active >= 0) story_button({{}, A::dismiss, 0});
            }
        }
    }

    // The question cutaway and the idle witness use a separate still at
    // the same placement as a movie. Do not expose a rectangle on pause.
    SDL_Texture* story_texture(const SceneLayer& layer)
    {
        if (story_layers_.size()==2 && &layer==&story_layers_.back() &&
            (!office_ || office_->shelf!=OfficeShelf::tapes)) {
            const auto& room = story_layers_.front();
            return artwork_.texture(layer.texture, &room.texture,
                {layer.position.x-room.position.x, layer.position.y-room.position.y});
        }
        return artwork_.texture(layer.texture);
    }

    void render_story()
    {
        using story::Phase;
        const auto& g = story_->game;
        const bool playing = story_playing();
        const bool tape = !playing && movie_ && office_->shelf == OfficeShelf::tapes;
        const bool wide = canvas_.x != 640;
        const story::Id question = playing ? scene_sequence_->cues.at(scene_sequence_->current).question : 0;
        // Lay out the picture once in logical units. All restored textures go
        // straight to the output, including the foreground of a held pose.
        const auto place = [&](SDL_FRect original, bool full = false, bool document = false) {
            if (!wide) return original;
            // Hold the interview framing through the answer. Other movies can
            // use the entire picture area now that the keys live on the buttons.
            const bool movie = playing && !story_->previewing && (!question || original.w < 1.7f*original.h);
            wide_.arrange(canvas_.x,original.w,original.h,full || movie,document);
            return wide_.picture;
        };
        if (!wide) fill_rect({0, 40, 640, 480},bar_black);
        if (reel_mode_ == ReelMode::credits) {
            const auto bitmap = scene_sequence_->cues.at(scene_sequence_->current).asset;
            const auto size = story_->dimensions(bitmap);
            story_->draw(bitmap, place({0,40,float(size.x),float(size.y)},true));
        } else if (!playing && g.phase == Phase::result && !g.directed_acquittal) {
            const auto& p = g.data->profile.end_title;
            const auto size = story_->dimensions(p.background);
            story_->draw(p.background,place({float(p.x+p.shift),40.f+p.y,float(size.x),float(size.y)},title_));
            if (!wide && !title_) fill_rect({0, 360, 640, 160}, bar_black);
        } else if (title_) {
            const auto& p = g.data->profile.title;
            const SDL_FRect dest{float(p.x+p.shift), 40.f+p.y, float(story_art_->w), float(story_art_->h)};
            check(artwork_.draw(story_art_, nullptr, place(dest,true)), "Could not draw title");
        } else if (office_->document && !playing) {
            place({0,0,float(office_->document->w),document_view_height()},true,true);
            render_document();
        } else if (tape && background_ && !story_layers_.empty()) {
            // Match the collection still exactly while switching to moving footage.
            const auto& r = story_layers_.front().position;
            const auto dest = place({float(r.x), 40.f+r.y, float(r.w), float(r.h)});
            check(artwork_.draw(background_, nullptr, dest), "Could not draw tape backdrop");
            if (texture_) {
                const float scale = dest.w/r.w;
                const SDL_FRect movie{dest.x+aperture_.x*scale, dest.y+(aperture_.y-r.y)*scale,
                                      aperture_.w*scale, aperture_.h*scale};
                check(SDL_RenderTexture(renderer_.get(), texture_.get(), nullptr, &movie), "Could not draw tape");
            }
        } else if (texture_ || background_ || !scene_layers_.empty()) {
            // Preserve the authored pixel grid even for 632/648-wide backgrounds.
            const auto size = !scene_layers_.empty() ? scene_layer_size_ :
                background_ ? SDL_Point{background_->w, background_->h} :
                SDL_Point{original_frame_.width, original_frame_.height};
            render_video(place({float(story_origin_.x), 40.f + story_origin_.y, float(size.x), float(size.y)}));
        } else if (!story_layers_.empty()) {
            const auto& base = story_layers_.front().position;
            const auto frame = place({float(base.x),40.f+base.y,float(base.w),float(base.h)});
            const float scale = frame.w/base.w;
            for (const auto& layer : story_layers_) {
                const auto& r = layer.position;
                const SDL_FRect dest{frame.x+(r.x-base.x)*scale,frame.y+(r.y-base.y)*scale,r.w*scale,r.h*scale};
                check(SDL_RenderTexture(renderer_.get(), story_texture(layer), nullptr, &dest), "Could not draw case artwork");
            }
            if (!wide && g.directed_acquittal) fill_rect({0, 360, 640, 160}, {0, 0, 0, 255});
        } else {
            const auto& p = g.data->profile.office;
            const SDL_FRect dest{float(p.x+p.shift), 40.f+p.y, float(office_->art->w), float(office_->art->h)};
            check(artwork_.draw(office_->art, nullptr, place(dest)), "Could not draw office");
        }
        const auto phase = [&]() -> std::string {
            if (playing && status_ == "Finish or skip the scene first") return "Finish or skip first";
            if (playing) return playing_ ? "Playing" : "Paused";
            if (!status_.empty()) return status_;
            if (title_) return {};
            if (office_->document) {
                if (!document_bar().limit) return office_->detail;
                return wide_.horizontal ? "Scroll" : "Scroll to read";
            }
            if (g.phase == Phase::office) {
                if (office_->shelf == OfficeShelf::tapes) {
                    if (wide && office_->collection) return "Tapes / " + office_->collections().at(*office_->collection).title;
                    return "Tapes";
                }
                if (office_->shelf == OfficeShelf::documents) return "Documents";
                if (g.active < 0 || story_->list) return "Office";
                if (wide) {
                    for (const auto& w : office_->catalog.witnesses)
                        if (w.id == 601+g.active) return canvas_.x < 750 ? w.title : "Interview / "+w.title;
                }
                return g.data->witnesses[g.active].name;
            }
            if (g.phase == Phase::prediction) return "Predict the verdict";
            if (!g.in_court()) return "Opening statement";
            if (g.phase == Phase::call) return "Call a witness";
            if (g.phase == Phase::result) return g.directed_acquittal ? "Ruling" : "Verdict";
            return (g.phase == Phase::defense ? "Defense / " : "Prosecution / ") + g.data->witnesses[g.active].name;
        }();
        const float right = wide ? settings_tab().x-(story_->previewing ? 100 : 15) :
            title_ ? 481 : playing ? 546 : 621;
        bar_status(phase, right);
        const story::Display view{office_->catalog,office_->shelf,office_->collection.value_or(-1),
            bool(office_->document),playing,title_,movie_finished() ? std::string_view{} : movie_path_,
            office_->document_id,!playing_,question};
        if (wide) story_->render_wide(view,wide_,find_disc(media_,1)->image);
        else story_->render(view);
    }


    void show_office()
    {
        auto* disc = find_disc(media_, 1);
        if (!disc) throw std::runtime_error("Open Disc 1 to enter the office");
        if (!office_) {
            office_.emplace(read_office(*disc));
            const auto& catalog = office_->catalog;
            std::clog << "Office loaded | " << catalog.witnesses.size() << " witness collections | "
                      << catalog.tapes.size() << " tape collections | " << catalog.documents.size() << " documents\n";
        }
        office_open_ = true;
        browsing_ = false;
        set_office_shelf(OfficeShelf::witnesses);
    }

    void close_office_preview(bool keep_music = false)
    {
        clear_movie();
        if (!keep_music) stop_scene_music();
        background_.reset();
        scene_layers_.clear();
        interview_.reset();
        scene_sequence_.reset();
        closing_.reset();
        if (office_) {
            office_->scroll_press.reset();
            office_->document.reset();
            office_->document_id = 0;
            office_->document_y = 0;
            office_->detail.clear();
        }
        status_.clear();
    }

    void set_office_shelf(OfficeShelf shelf, bool keep_music = false)
    {
        close_office_preview(keep_music);
        office_->shelf = shelf;
        office_->collection.reset();
        selection_ = scroll_ = 0;
    }

    void open_office_row(int row)
    {
        if (row >= office_->rows()) return;
        if (office_->shelf == OfficeShelf::documents) {
            const auto& document = office_->catalog.documents[row];
            auto& disc = *find_disc(media_, 1);
            auto artwork = read_art(disc.image, disc.graphics, document.artwork, cue::ArtKind::evidence);
            history_.documents.insert(document.artwork.bitmap);
            close_office_preview(story_visible());
            office_->document = std::move(artwork);
            office_->document_id = document.artwork.bitmap;
            office_->detail = document.title;
            std::clog << "Office document | tBMP:" << document.artwork.bitmap << '\n';
        } else if (!office_->collection) {
            close_office_preview();
            office_->collection = row;
            selection_ = scroll_ = 0;
        } else {
            const auto& collection = office_->collections()[*office_->collection];
            const auto& clip = collection.clips[row];
            open_movie(clip.path);
            office_->detail = collection.title + " / " + clip.title;
            std::clog << "Office clip | " << clip.path << '\n';
        }
    }

    void click_office(float x, float y)
    {
        for (const auto& tab : office_tabs) {
            if (contains(tab.box, x, y)) { set_office_shelf(tab.shelf); return; }
        }
        if (office_->shelf == OfficeShelf::witnesses && office_->detail.empty() && contains(ask_questions, x, y)) {
            show_interviews(mohawk::InterviewLocation::office);
            return;
        }
        if (office_->detail.empty() && contains(go_to_trial_button, x, y)) {
            start_trial_opening();
            return;
        }
        if (!office_->detail.empty() && contains(preview_back, x, y)) {
            close_office_preview();
        } else if (office_->collection && contains(collection_back, x, y)) {
            set_office_shelf(office_->shelf);
        } else if (contains(office_rail, x, y) && y >= office_row_y) {
            const auto row = static_cast<int>((y - office_row_y) / office_row_height);
            const auto item = scroll_ + row;
            if (row < visible_office_rows && item < office_->rows()) {
                selection_ = item;
                open_office_row(item);
            }
        }
    }

    InterviewDesk read_interviews(DiscMedia& disc)
    {
        const auto number = std::to_string(disc.number);
        const auto location = disc.number == 2 ? mohawk::InterviewLocation::courtroom : mohawk::InterviewLocation::office;
        const auto resources = "RSRC" + number + '/';
        InterviewDesk desk{location,
            mohawk::Archive(disc.image.open_file(disc.shared)),
            mohawk::Archive(disc.image.open_file(disc.assets)),
            mohawk::Archive(disc.image.open_file(resources + "AUDIO" + number + ".MHK"))};
        desk.witnesses = mohawk::read_interview_witnesses(desk.shared, location);
        if (desk.witnesses.empty()) throw std::runtime_error("The disc has no witness interview topics");
        if (location == mohawk::InterviewLocation::courtroom) {
            const auto first_set = desk.witnesses.front().topics.front().question_sets.front();
            const auto questions = mohawk::read_interview_questions(desk.shared, first_set);
            if (questions.empty()) throw std::runtime_error("The courtroom topic has no questions");
            const auto clips = mohawk::read_movie_sequence(desk.assets.read("ASET", questions.front().answer_asset));
            desk.art = read_art(disc.image, disc.graphics, clips.front().background);
        }
        return desk;
    }

    void show_interviews(mohawk::InterviewLocation location)
    {
        if (interview_ && interview_->location == location) return;
        const bool courtroom = location == mohawk::InterviewLocation::courtroom;
        auto* disc = find_disc(media_, courtroom ? 2 : 1);
        if (!disc) {
            throw std::runtime_error(courtroom ? "Open Disc 2 to enter the courtroom" : "Open Disc 1 to interview witnesses");
        }
        if (!courtroom && !office_open_) show_office();
        auto desk = read_interviews(*disc);
        if (courtroom) {
            std::clog << "Courtroom opened | " << desk.witnesses.size() << " witnesses | " << disc->image.volume_label() << '\n';
        } else if (office_->shelf == OfficeShelf::witnesses && office_->collection) {
            const auto& name = office_->collections()[*office_->collection].title;
            const auto same_letter = [](unsigned char a, unsigned char b) { return std::toupper(a) == std::toupper(b); };
            const auto witness = std::ranges::find_if(desk.witnesses, [&](const auto& entry) {
                return std::ranges::equal(entry.name, name, same_letter);
            });
            if (witness != desk.witnesses.end()) desk.witness = static_cast<int>(witness - desk.witnesses.begin());
        }
        close_office_preview();
        interview_.emplace(std::move(desk));
        if (courtroom) trial_entered_ = true;
        browsing_ = false;
        selection_ = scroll_ = 0;
    }

    void append_asset(SceneSequence& sequence, DiscMedia& disc, std::uint16_t id)
    {
        mohawk::Archive assets(disc.image.open_file(disc.assets));
        auto steps = mohawk::read_scene_sequence(assets.read("ASET", id));
        if (steps.empty()) throw std::runtime_error("The scene asset contains no playable cues");
        for (auto& step : steps) {
            if (step.movie) {
                const auto path = "MOVIES" + std::to_string(disc.number) + '/' + step.movie->movie;
                if (!std::ranges::binary_search(disc.movies, path)) throw std::runtime_error("Scene movie missing from the disc: " + path);
            }
            sequence.cues.push_back({disc.number, id, std::move(step)});
        }
    }

    std::unique_ptr<DiscMedia> matching_disc(DiscMedia& existing, const fs::path& path)
    {
        auto other = std::make_unique<DiscMedia>(path);
        if (existing.number == 1) validate_disc_pair(existing, *other);
        else validate_disc_pair(*other, existing);
        return other;
    }

    std::unique_ptr<DiscMedia> locate_other_disc(DiscMedia& existing)
    {
        const auto& saved = existing.number == 1 ? disc_paths_.second : disc_paths_.first;
        const auto try_path = [&](const fs::path& path) -> std::unique_ptr<DiscMedia> {
            if (path.empty() || path == existing.source) return {};
            try {
                return matching_disc(existing, path);
            } catch (const std::exception&) {
                return {};
            }
        };
        if (auto other = try_path(saved)) return other;
        for (const auto& path : cue::neighboring_discs(existing.source, existing.number == 1 ? 2 : 1)) {
            if (path == saved) continue;
            if (auto other = try_path(path)) return other;
        }
        return {};
    }

    void attach_case_disc(std::unique_ptr<DiscMedia> addition)
    {
        const auto number = addition->number;
        auto movies = movies_;
        auto tapes = tape_names_;
        append_catalog(*addition, movies, tapes);
        std::ranges::sort(movies);
        media_.push_back(std::move(addition));
        std::ranges::sort(media_, {}, [](const auto& disc) { return disc->number; });
        movies_ = std::move(movies);
        tape_names_ = std::move(tapes);
        remember_discs();
        std::clog << "Disc " << number << " attached to the current case\n";
    }

    DiscMedia* require_case_disc(DiscMedia& existing, std::uint16_t number, FileSelection purpose)
    {
        if (auto* disc = find_disc(media_, number)) return disc;
        if (auto other = locate_other_disc(existing)) {
            attach_case_disc(std::move(other));
            return find_disc(media_, number);
        }
        status_ = "Select Disc " + std::to_string(number) + " to continue";
        choose_disc(purpose, number);
        return nullptr;
    }

    void start_trial_opening()
    {
        auto* first = find_disc(media_, 1);
        if (!first) throw std::runtime_error("Open Disc 1 to start the trial");
        auto* second = require_case_disc(*first, 2, FileSelection::start_trial);
        if (!second) return;
        if (trial_entered_) {
            show_interviews(mohawk::InterviewLocation::courtroom);
            return;
        }
        SceneSequence opening{SceneDestination::courtroom};
        // The two trial introduction reels lead into the first Disc 2 opening reel.
        append_asset(opening, *first, 220);
        append_asset(opening, *first, 221);
        append_asset(opening, *second, 222);
        if (opening.cues.empty()) throw std::runtime_error("The trial opening has no scene cues");
        close_office_preview();
        scene_sequence_.emplace(std::move(opening));
        try {
            show_scene_cue();
        } catch (...) {
            close_office_preview();
            throw;
        }
    }

    bool showing_trial_opening() const
    {
        return scene_sequence_ && scene_sequence_->destination == SceneDestination::courtroom;
    }

    checkpoint::VerdictPosition select_verdict(DiscMedia& first, const courtroom::Score& score)
    {
        mohawk::Archive shared(first.image.open_file(first.shared));
        const auto bands = mohawk::read_gadget_entries(shared.read("GADG", 5425));
        return {courtroom::theft_asset(score), courtroom::homicide_asset(score.total(), bands)};
    }

    void open_case_review()
    {
        if (!interview_ || interview_->location != mohawk::InterviewLocation::courtroom || interview_->turn) return;
        closing_ = courtroom::score_case(history_, interview_->witnesses);
        status_.clear();
        std::clog << "Closing arguments | score " << closing_->total() << " / 100\n";
    }

    SceneSequence read_verdict_sequence(DiscMedia& first, const checkpoint::VerdictPosition& position)
    {
        const auto outcome = courtroom::homicide_outcome(position.homicide_asset);
        SceneSequence sequence{SceneDestination::verdict};
        append_asset(sequence, first, 5900); // The jury returns.
        append_asset(sequence, first, 370);  // The defendant rises.
        append_asset(sequence, first, position.theft_asset);
        append_asset(sequence, first, 372);  // The court reads the second charge.
        append_asset(sequence, first, position.homicide_asset);
        append_asset(sequence, first, outcome.news_asset);
        return sequence;
    }

    void submit_trial()
    {
        if (!closing_ || !closing_->can_submit()) return;
        auto& second = *find_disc(media_, 2);
        auto* first = require_case_disc(second, 1, FileSelection::submit_trial);
        if (!first) return;
        const auto position = select_verdict(*first, *closing_);
        auto sequence = read_verdict_sequence(*first, position);
        const TrialResult result{position, *closing_};
        verdict_ = result;
        std::clog << "Case submitted | score " << result.score.total() << " | grand theft ASET:" << position.theft_asset
                  << " | murder ASET:" << position.homicide_asset << '\n';
        play_verdict(std::move(sequence));
    }

    bool showing_verdict() const
    {
        return scene_sequence_ && scene_sequence_->destination == SceneDestination::verdict;
    }

    bool on_verdict_screen() const
    {
        return verdict_ && !browsing_ && !movie_ && !scene_sequence_;
    }

    void play_verdict(SceneSequence sequence)
    {
        show_trial_result();
        scene_sequence_.emplace(std::move(sequence));
        try {
            show_scene_cue();
        } catch (...) {
            show_trial_result();
            throw;
        }
    }

    void replay_verdict()
    {
        play_verdict(read_verdict_sequence(*find_disc(media_, 1), verdict_->position));
    }

    void show_trial_result()
    {
        close_office_preview();
        office_open_ = browsing_ = false;
    }

    void finish_verdict()
    {
        show_trial_result();
        verdict_->position.viewed = true;
        std::clog << "Verdict complete | grand theft ASET:" << verdict_->position.theft_asset
                  << " | murder ASET:" << verdict_->position.homicide_asset << " | score " << verdict_->score.total() << '\n';
    }

    void new_case()
    {
        start_story(false);
    }

    bool showing_asset_preview() const
    {
        return scene_sequence_ && scene_sequence_->destination == SceneDestination::asset_preview;
    }

    void close_asset_preview()
    {
        close_office_preview();
        browsing_ = !movies_.empty();
    }

    void apply_positioned_layers(DiscMedia& disc, std::span<const mohawk::PositionedStill> artwork, bool full_canvas)
    {
        mohawk::Archive graphics(disc.image.open_file(disc.graphics));
        mohawk::IndexedPalette palette{};
        for (const auto& layer : artwork) {
            mohawk::apply_palette(palette, graphics.read("tPAL", layer.artwork.palette));
        }
        std::vector<SceneLayer> layers;
        for (const auto& layer : artwork) {
            auto texture = make_art(mohawk::decode_bitmap(graphics.read("tBMP", layer.artwork.bitmap)), palette,
                                    layer.overlay ? cue::ArtKind::overlay : cue::ArtKind::scene);
            const SDL_Rect position{layer.x, layer.y, texture->w, texture->h};
            layers.push_back({std::move(texture), position, layer.overlay});
        }
        const auto backdrop = std::ranges::find_if(layers, [](const auto& layer) {
            return !layer.overlay && layer.position.x == 0 && layer.position.y == 0;
        });
        if (backdrop != layers.end()) {
            scene_layers_.clear();
            scene_layer_size_ = full_canvas ? SDL_Point{positioned_scene_width, positioned_scene_height}
                : SDL_Point{backdrop->position.w, backdrop->position.h};
        } else if (scene_layers_.empty()) {
            scene_layer_size_ = {positioned_scene_width, positioned_scene_height};
        }
        for (const auto& layer : layers) {
            if (!within_canvas(layer.position, scene_layer_size_.x, scene_layer_size_.y)) {
                throw std::runtime_error("A bitmap is outside the positioned scene");
            }
        }
        if (std::ranges::any_of(layers, &SceneLayer::overlay)) {
            std::erase_if(scene_layers_, [](const auto& layer) { return layer.overlay; });
        }
        std::ranges::move(layers, std::back_inserter(scene_layers_));
        background_.reset();
    }

    std::vector<std::byte> load_scene_midi(DiscMedia& source, std::uint16_t id)
    {
        const auto read_track = [id](disc::Image& image, std::string_view name) -> std::optional<std::vector<std::byte>> {
            mohawk::Archive archive(image.open_file(name));
            if (std::ranges::none_of(archive.resources(), [id](const auto& resource) {
                return resource.type == "tMID" && resource.id == id;
            })) return std::nullopt;
            return mohawk::read_midi(archive.read("tMID", id));
        };
        const auto disc = std::to_string(source.number);
        if (auto midi = read_track(source.image, "RSRC" + disc + "/MIDI" + disc + "WIN.MHK")) return std::move(*midi);
        if (auto* first = find_disc(media_, 1); first && std::ranges::any_of(first->image.list({}), [](const auto& entry) {
            return entry.name == "MIDI3WIN.MHK" && !entry.is_directory;
        })) {
            if (auto midi = read_track(first->image, "MIDI3WIN.MHK")) return std::move(*midi);
        }
        throw std::runtime_error("MIDI resource not found: tMID:" + std::to_string(id));
    }

    void stop_scene_music()
    {
        if (!music_) return;
        std::clog << "Scene MIDI stopped | tMID:" << music_->resource << '\n';
        music_.reset();
    }

    void queue_scene_music()
    {
        constexpr auto audio_ahead = cue::audio_rate * cue::audio_channels * static_cast<int>(sizeof(float)) / 12;
        if (!music_ || music_->end) return;
        auto* stream = music_->output.get();
        auto queued = SDL_GetAudioStreamQueued(stream);
        check(queued >= 0, "Could not inspect queued MIDI audio");
        while (queued < audio_ahead) {
            const auto samples = synthesizer_->render();
            if (samples.empty()) {
                if (!music_->pending.empty()) {
                    synthesizer_->start(music_->pending, true);
                    music_->pending.clear();
                    std::clog << "Scene MIDI started after fade | tMID:" << music_->resource << '\n';
                    continue;
                }
                music_->end = true;
                check(SDL_FlushAudioStream(stream), "Could not finish MIDI audio");
                break;
            }
            const auto bytes = static_cast<int>(samples.size_bytes());
            check(SDL_PutAudioStreamData(stream, samples.data(), bytes), "Could not queue MIDI audio");
            queued += bytes;
        }
    }

    void set_scene_music(DiscMedia& disc, std::uint16_t id, bool quiet)
    {
        const bool interactive = story_visible() && !quiet;
        if (interactive && music_ && !music_->end) {
            if (music_->resource == id) return;
            // 14:0554 plays the shared volume-controller track over the
            // outgoing score. 14:072d starts the last requested cue at its end.
            if (fade_midi_.empty()) fade_midi_ = load_scene_midi(disc, 1303);
            auto next = id ? load_scene_midi(disc, id) : std::vector<std::byte>{};
            synthesizer_->fade(fade_midi_);
            if (synthesizer_->fading()) {
                music_->pending = std::move(next);
                music_->resource = id;
                std::clog << "Scene MIDI fade | tMID:1303 | next " << id << '\n';
                return;
            }
        }
        stop_scene_music();
        if (id == 0 || quiet) return;
        if (!SDL_WasInit(SDL_INIT_AUDIO)) {
            status_ = "MIDI audio output is unavailable";
            return;
        }
        try {
            const SDL_AudioSpec format{SDL_AUDIO_F32, cue::audio_channels, cue::audio_rate};
            Audio output(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr), SDL_DestroyAudioStream);
            check(output != nullptr, "Could not open MIDI audio output");
            const auto midi = load_scene_midi(disc, id);
            if (synthesizer_) synthesizer_->start(midi, interactive);
            else synthesizer_.emplace(midi, interactive, soundfont_);
            music_.emplace(id, std::move(output));
            queue_scene_music();
            if (playing_) check(SDL_ResumeAudioStreamDevice(music_->output.get()), "Could not start MIDI audio output");
            std::clog << "Scene MIDI started | Disc " << disc.number << " | tMID:" << id << '\n';
        } catch (const std::exception& error) {
            music_.reset();
            report(error);
        }
    }

    void show_scene_cue(bool quiet = false, bool continue_prompt = false)
    {
        auto& sequence = *scene_sequence_;
        const auto& cue = sequence.cues[sequence.current];
        const auto& step = cue.step;
        auto& disc = *find_disc(media_, cue.disc);
        const auto number = std::to_string(cue.disc);
        sequence.cutaway_at.reset();
        if (cue.entry_music) set_scene_music(disc, cue.entry_music, quiet);
        if (story_playing() && cue.disc == 1 && cue.asset == 250 && step.wait == mohawk::SceneWait::timer)
            set_scene_music(disc, office_theme(), quiet);
        const bool opening = showing_trial_opening();
        const bool answer = sequence.destination == SceneDestination::interview_followup;
        const bool verdict = showing_verdict();
        const auto context = answer ? " | QUES:" + std::to_string(interview_->turn->question)
            : " | Disc " + number + " | ASET:" + std::to_string(cue.asset);
        const bool full_canvas = step.movie && step.movie->full_canvas;
        const bool positioned = full_canvas || step.layers.size() > 1 || std::ranges::any_of(step.layers, [](const auto& layer) {
            return layer.x != 0 || layer.y != 0 || layer.overlay;
        });
        if (step.movie) {
            const auto path = "MOVIES" + number + '/' + step.movie->movie;
            const bool backdrop = !positioned && !step.layers.empty() && (!answer || cue.disc == 2);
            prepare_movie(path, quiet, backdrop ? step.movie : std::nullopt);
            sequence.narration_end.reset();
            sequence.media_start = sequence.current;
            if (answer && status_.empty()) status_ = "Playing answer";
        } else if (step.narration) {
            mohawk::Archive audio(disc.image.open_file("RSRC" + number + "/AUDIO" + number + ".MHK"));
            const auto resource = audio.read("tWAV", *step.narration);
            const auto wave = mohawk::read_pcm_wave(resource);
            if (story_playing() && cue.asset == 0) {
                if (!continue_prompt) {
                    set_playing(false);
                    paused_at_ = 0;
                }
                if (reel_mode_ == ReelMode::turn && sequence.current+1 < sequence.cues.size()) {
                    const auto& next = sequence.cues[sequence.current+1].step;
                    // 04:2352 uses the whole tWAV size and integer milliseconds.
                    if (!next.layers.empty()) sequence.cutaway_at = next.movie && resource.size() > 11000
                        ? ((resource.size()-11000) / 11) / 1000.0 : 0.0;
                }
            } else clear_movie();
            if (!continue_prompt) audio_ = quiet ? Audio(nullptr, SDL_DestroyAudioStream) : open_pcm_audio(wave);
            sequence.narration_end = static_cast<double>(wave.samples.size()) / wave.sample_rate;
            sequence.media_start = sequence.current;
            status_ = audio_ ? "Playing narration" : "Narration audio is unavailable";
        } else if (movie_ && movie_finished() && std::ranges::any_of(step.layers, [](const auto& layer) {
            return !layer.overlay && layer.x == 0 && layer.y == 0;
        })) {
            clear_movie();
            sequence.media_start.reset();
            status_.clear();
        }

        if (story_playing()) {
            // The NIS matte spans the whole playfield, without the artwork inset.
            if (full_canvas) story_origin_ = {0, 0};
            else if (!step.layers.empty()) story_origin_ = {step.layers.front().shift, 4};
            else if (step.movie) story_origin_ = {step.movie->x, step.movie->y + 4};
        }
        if (positioned) {
            apply_positioned_layers(disc, step.layers, full_canvas);
            if (step.movie) {
                const auto [width, height] = movie_->video_size();
                const SDL_Rect canvas{0, 0, scene_layer_size_.x, scene_layer_size_.y};
                // Both discs store full-canvas movies at 256x192 for the 640x480 playfield.
                aperture_ = full_canvas ? canvas : SDL_Rect{step.movie->x, step.movie->y, width, height};
                if (!SDL_HasRectIntersection(&aperture_, &canvas)) {
                    throw std::runtime_error("The movie opening is outside the positioned scene");
                }
            }
        } else if (!step.movie && !step.layers.empty()) {
            background_ = read_art(disc.image, disc.graphics, step.layers.front().artwork);
            scene_layers_.clear();
        }

        if (step.midi) {
            if (step.suspend_music && music_) sequence.suspended_music = music_->resource;
            set_scene_music(disc, *step.midi, quiet);
            if (music_ && !step.movie && !step.narration) status_ = "Playing soundtrack";
        }
        if (step.wait == mohawk::SceneWait::timer) sequence.deadline = playhead() + step.milliseconds / 1000.0;
        if (positioned) {
            std::clog << "Positioned scene" << context;
            for (const auto& layer : step.layers) std::clog << " | tBMP:" << layer.artwork.bitmap;
            if (step.movie) std::clog << " | " << movie_path_;
        } else if (step.movie) {
            std::clog << (opening ? "Trial movie" : answer ? "Interview answer" : verdict ? "Verdict movie" : "Asset movie")
                      << context << " | " << movie_path_;
        } else if (step.narration) {
            std::clog << (opening ? "Trial narration" : answer ? "Interview narration" : "Asset narration") << context
                      << " | tWAV:" << *step.narration;
        } else if (!step.layers.empty()) {
            std::clog << (opening ? "Trial still" : answer ? "Interview still" : "Asset still") << context;
        } else {
            std::clog << "Scene wait" << context;
        }
        if (step.wait == mohawk::SceneWait::timer) std::clog << " | " << step.milliseconds << " ms";
        if (!positioned && !step.movie && !step.narration) {
            for (const auto& layer : step.layers) std::clog << " | tBMP:" << layer.artwork.bitmap;
        }
        std::clog << '\n';
        if (!quiet) set_playing(true);
    }

    void advance_scene()
    {
        auto& seq = *scene_sequence_;
        const auto& cue = seq.cues[seq.current];
        if (seq.suspended_music && (cue.step.wait == mohawk::SceneWait::movie ||
                                   cue.step.wait == mohawk::SceneWait::media)) {
            set_scene_music(*find_disc(media_, cue.disc), std::exchange(seq.suspended_music, 0), false);
        }
        if (++scene_sequence_->current < scene_sequence_->cues.size()) {
            show_scene_cue();
            return;
        }
        set_playing(false);
        if (story_playing()) {
            finish_story_reel();
        } else if (showing_trial_opening()) {
            std::clog << "Trial opening complete\n";
            show_interviews(mohawk::InterviewLocation::courtroom);
        } else if (showing_verdict()) {
            finish_verdict();
        } else if (showing_asset_preview()) {
            close_asset_preview();
            status_ = "Asset playback finished";
            std::clog << status_ << '\n';
        } else {
            stop_scene_music();
            scene_sequence_.reset();
            finish_interview_answer();
        }
    }

    void cancel_interview_turn()
    {
        clear_movie();
        stop_scene_music();
        background_.reset();
        scene_layers_.clear();
        scene_sequence_.reset();
        interview_->turn.reset();
        status_.clear();
    }

    void back_from_interview()
    {
        const bool canceled_question = interview_->turn.has_value();
        cancel_interview_turn();
        if (canceled_question) return;
        if (interview_->topic) {
            interview_->topic.reset();
            interview_->followup.reset();
            interview_->questions.clear();
        } else if (interview_->witness) {
            interview_->witness.reset();
        } else {
            interview_.reset();
            browsing_tapes_ = false;
            browsing_ = !office_open_ && !movies_.empty();
        }
        selection_ = scroll_ = 0;
    }

    std::vector<mohawk::InterviewQuestion> read_starting_questions(mohawk::Archive& shared, const mohawk::InterviewTopic& topic)
    {
        std::vector<mohawk::InterviewQuestion> questions;
        for (const auto set : topic.question_sets) {
            for (auto& question : mohawk::read_interview_questions(shared, set)) {
                if (std::ranges::none_of(questions, [&](const auto& item) { return item.id == question.id; })) {
                    questions.push_back(std::move(question));
                }
            }
        }
        return questions;
    }

    void open_interview_row(int row)
    {
        if (interview_->turn || row < 0 || row >= interview_->rows()) return;
        if (interview_->topic) {
            ask_interview_question(interview_->questions[row]);
        } else if (interview_->witness) {
            const auto& topic = interview_->witnesses[*interview_->witness].topics[row];
            interview_->questions = read_starting_questions(interview_->shared, topic);
            interview_->topic = row;
            interview_->followup.reset();
            selection_ = scroll_ = 0;
            if (interview_->location == mohawk::InterviewLocation::courtroom) {
                std::clog << "Courtroom topic | " << topic.question_sets.size() << " question sets | "
                          << interview_->questions.size() << " choices\n";
            } else {
                std::clog << "Interview topic | QSET:" << topic.question_sets.front() << " | " << interview_->questions.size() << " choices\n";
            }
        } else {
            interview_->witness = row;
            selection_ = scroll_ = 0;
        }
    }

    void ask_interview_question(const mohawk::InterviewQuestion& question)
    {
        const std::uint16_t disc = interview_->location == mohawk::InterviewLocation::courtroom ? 2 : 1;
        const auto movie_directory = "MOVIES" + std::to_string(disc) + '/';
        std::vector<SceneCue> answer;
        for (auto& step : mohawk::read_scene_sequence(interview_->assets.read("ASET", question.answer_asset))) {
            if (step.movie) {
                const auto path = movie_directory + step.movie->movie;
                if (std::ranges::find(movies_, path) == movies_.end()) {
                    throw std::runtime_error("Response movie missing from the disc: " + path);
                }
            }
            answer.push_back({disc, question.answer_asset, std::move(step)});
        }
        if (answer.empty()) throw std::runtime_error("The response asset has no playable scenes");
        auto next_questions = mohawk::read_interview_questions(interview_->shared, question.followup);
        const auto resource = interview_->audio.read("tWAV", question.prompt);
        const auto wave = mohawk::read_pcm_wave(resource);
        auto prompt = open_pcm_audio(wave);

        cancel_interview_turn();
        interview_->turn.emplace(InterviewTurn{question.id, question.followup, std::move(answer), std::move(next_questions),
            static_cast<double>(wave.samples.size()) / wave.sample_rate});
        try {
            if (prompt) {
                audio_ = std::move(prompt);
                status_ = "Playing question";
                std::clog << "Interview prompt | QUES:" << question.id << " | tWAV:" << question.prompt << '\n';
                set_playing(true);
            } else {
                SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Question audio output is unavailable");
                show_interview_answer();
            }
        } catch (...) {
            cancel_interview_turn();
            throw;
        }
    }

    Audio open_pcm_audio(mohawk::PcmWave wave)
    {
        if (wave.samples.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            throw std::runtime_error("The audio resource is too large");
        }
        Audio stream(nullptr, SDL_DestroyAudioStream);
        if (SDL_WasInit(SDL_INIT_AUDIO)) {
            const SDL_AudioSpec format{SDL_AUDIO_U8, 1, wave.sample_rate};
            stream.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr));
        }
        if (stream) {
            check(SDL_PutAudioStreamData(stream.get(), wave.samples.data(), static_cast<int>(wave.samples.size())),
                "Could not queue PCM audio");
            check(SDL_FlushAudioStream(stream.get()), "Could not finish queuing PCM audio");
        }
        return stream;
    }

    void show_interview_answer()
    {
        auto& turn = *interview_->turn;
        turn.showing_answer = true;
        scene_sequence_.emplace(SceneSequence{SceneDestination::interview_followup, std::move(turn.answer)});
        show_scene_cue();
    }

    void finish_interview_answer()
    {
        auto& turn = *interview_->turn;
        const auto& witness = interview_->witnesses[*interview_->witness];
        const auto& topic = witness.topics[*interview_->topic];
        const std::uint16_t disc = interview_->location == mohawk::InterviewLocation::courtroom ? 2 : 1;
        history_.answers.push_back({disc, witness.id, topic.id, turn.question});
        interview_->followup = turn.followup;
        interview_->questions = std::move(turn.next_questions);
        selection_ = scroll_ = 0;
        status_ = interview_->questions.empty() ? "Topic complete" : "Choose a follow-up question";
        std::clog << "Interview follow-up | QSET:" << turn.followup << " | " << interview_->questions.size() << " choices\n";
        interview_->turn.reset();
    }

    void click_interview(float x, float y)
    {
        if (interview_->location == mohawk::InterviewLocation::courtroom && contains(close_arguments_button, x, y)) {
            open_case_review();
            return;
        }
        if (contains(preview_back, x, y)) {
            back_from_interview();
            return;
        }
        if (interview_->turn || !contains(office_rail, x, y) || y < interview_row_y) return;
        const auto row = static_cast<int>((y - interview_row_y) / interview_row_height);
        if (row < visible_interview_rows && scroll_ + row < interview_->rows()) {
            selection_ = scroll_ + row;
            open_interview_row(selection_);
        }
    }

    float document_scale() const
    {
        return std::min(1.0f, (office_preview.w - 12) / office_->document->w);
    }

    float document_view_height() const
    {
        const float height = story_ ? float(story_->game.data->profile.document.height) : office_preview.h / document_scale();
        return std::min(static_cast<float>(office_->document->h), height);
    }

    void scroll_document(float delta)
    {
        office_->document_y = std::clamp(office_->document_y + delta, 0.0f,
            static_cast<float>(office_->document->h) - document_view_height());
    }

    DocumentBar document_bar() const
    {
        return {story_->game.data->profile.document, *office_, wide_.width ? &wide_.picture : nullptr};
    }

    static bool document_key(SDL_Keycode key)
    {
        return key == SDLK_UP || key == SDLK_DOWN || key == SDLK_PAGEUP || key == SDLK_PAGEDOWN ||
               key == SDLK_HOME || key == SDLK_END;
    }

    bool document_ready() const
    {
        return story_visible() && office_->document && menu_ < 0 && !story_->confirm && !story_playing();
    }

    void press_document(SDL_FPoint mouse)
    {
        const auto bar = document_bar();
        if (!bar.steps) return;
        const int increment = bar.increment(mouse);
        if (!increment && !SDL_PointInRectFloat(&mouse, &bar.thumb)) return;
        story_->mouse = mouse;
        story_->focus = -1;
        office_->scroll_press = OfficeDesk::ScrollPress{increment, mouse.y - bar.thumb.y, SDL_GetTicks() + 200};
        if (increment) office_->document_y = float(bar.offset(bar.position + increment));
    }

    void poll_document(Uint64 now)
    {
        if (!document_ready()) {
            office_->scroll_press.reset();
            return;
        }
        auto& press = *office_->scroll_press;
        if (!press.steps || now < press.repeat_at) return;
        const auto bar = document_bar();
        if (bar.increment(story_->mouse) == press.steps)
            office_->document_y = float(bar.offset(bar.position + press.steps));
        press.repeat_at = now + 50;
    }

    void report(const std::exception& error)
    {
        status_ = error.what();
        std::cerr << "cue-play: " << status_ << '\n';
    }

    void show_picker(std::shared_ptr<Selection> selection, const std::string& title,
                     std::span<SDL_DialogFileFilter> filters, const fs::path& location = {})
    {
#ifndef IN1D_STORY_TEST
        const auto initial = location.u8string();
        const auto type = selection->purpose == FileSelection::save_case ? SDL_FILEDIALOG_SAVEFILE : SDL_FILEDIALOG_OPENFILE;
        const auto props = SDL_CreateProperties();
        if (!props || !SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window_.get()) ||
            !SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, filters.data()) ||
            !SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, filters.size()) ||
            !SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, selection->purpose == FileSelection::open_media) ||
            (!initial.empty() && !SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING,
                                                        reinterpret_cast<const char*>(initial.c_str()))) ||
            !SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title.c_str())) {
            if (props) SDL_DestroyProperties(props);
            check(false, "Could not prepare the file picker");
        }
        SDL_ShowFileDialogWithProperties(type, selected_files, new std::shared_ptr<Selection>(selection), props);
        SDL_DestroyProperties(props);
#endif
        pending_ = std::move(selection);
    }

    void choose_disc(FileSelection purpose = FileSelection::open_media, std::uint16_t number = 0,
                     const cue::DiscPaths& choices = {}, bool retry = false)
    {
        if (pending_) return;
        auto selection = std::make_shared<Selection>();
        selection->purpose = purpose;
        selection->number = number;
        selection->choices = choices;
        std::string title = retry ? "Invalid selection. " : "";
        if (purpose == FileSelection::open_media) {
            title += number ? "Locate Disc 1 or both game discs" : "Choose one or both game discs";
        } else {
            title += "Locate Disc " + std::to_string(number);
            if (purpose == FileSelection::setup_other && number == 2) title += " (Cancel to play Disc 1 for now)";
        }
        static SDL_DialogFileFilter filters[]{{"CUE sheets and ISO images", "cue;iso;CUE;ISO"}};
        show_picker(std::move(selection), title, filters);
    }

    void choose_case(bool save)
    {
        auto selection = std::make_shared<Selection>();
        selection->purpose = save ? FileSelection::save_case : FileSelection::load_case;
        static SDL_DialogFileFilter filters[]{{"In the 1st Degree cases", "in1d;IN1D"}, {"All files", "*"}};
        std::error_code error;
        auto folder = last_case_.parent_path();
        if (!fs::is_directory(folder, error)) folder = settings_file_.parent_path();
        fs::path location = folder / "";
        if (save) location = folder / new_case_name();
        else if (fs::is_regular_file(last_case_, error)) location = last_case_;
        show_picker(std::move(selection), save ? "Save case" : "Load case",
                    std::span{filters}.first(save ? 1 : 2), location);
    }

    void save_selected_case(fs::path path)
    {
        const auto suffix = path.extension().u8string();
        if (SDL_strcasecmp(reinterpret_cast<const char*>(suffix.c_str()), ".in1d") != 0) {
            path += ".in1d";
            // The native overwrite prompt only covers the name it returned.
            if (fs::exists(path)) {
                const auto name = path.filename().u8string();
                const auto message = std::string(name.begin(), name.end()) + " already exists. Replace this case?";
                const SDL_MessageBoxButtonData buttons[]{
                    {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Cancel"},
                    {0, 1, "Replace"}};
                const SDL_MessageBoxData dialog{SDL_MESSAGEBOX_WARNING, window_.get(), "Replace case?",
                                                message.c_str(), 2, buttons, nullptr};
                int button = 0;
                check(SDL_ShowMessageBox(&dialog, &button), "Could not confirm replacing the case");
                if (button != 1) return;
            }
        }
        save_case(path);
    }

    void finish_selection()
    {
        if (!pending_ || !pending_->ready.load(std::memory_order_acquire)) return;
        auto selection = std::move(pending_);
        const bool cancelled = selection->paths.empty();
        try {
            if (!selection->error.empty()) throw std::runtime_error(selection->error);
            if (selection->purpose == FileSelection::setup_other) {
                const auto& first_pick = selection->number == 2 ? selection->choices.first : selection->choices.second;
                selection->paths.push_back(first_pick);
                open_discs(selection->paths);
            } else if (cancelled) {
                if (panel_pause_) close_panel();
                return;
            } else if (selection->purpose == FileSelection::save_case) {
                save_selected_case(selection->paths.front());
            } else if (selection->purpose == FileSelection::load_case) {
                load_case(selection->paths.front());
            } else if (selection->purpose == FileSelection::open_media) {
                open_discs(selection->paths, OpenMode::setup);
            } else if (selection->purpose == FileSelection::resume_disc) {
                auto& choices = selection->choices;
                (selection->number == 1 ? choices.first : choices.second) = selection->paths.front();
                load_case(selection->case_path, choices);
            } else if (selection->purpose == FileSelection::story_trial && story_ && !story_playing() &&
                       story_->game.phase == story::Phase::office) {
                auto* first = find_disc(media_, 1);
                if (!first) throw std::runtime_error("Open Disc 1 to begin");
                if (!find_disc(media_, 2)) attach_case_disc(matching_disc(*first, selection->paths.front()));
                story_choice(story::trial);
            } else if (selection->purpose == FileSelection::start_trial && office_open_ && !interview_ && !showing_trial_opening()) {
                auto* first = find_disc(media_, 1);
                if (!first) throw std::runtime_error("Open Disc 1 to start the trial");
                if (!find_disc(media_, 2)) attach_case_disc(matching_disc(*first, selection->paths.front()));
                start_trial_opening();
            } else if (selection->purpose == FileSelection::submit_trial && closing_) {
                auto* second = find_disc(media_, 2);
                if (!second) throw std::runtime_error("Open Disc 2 to restore the courtroom");
                if (!find_disc(media_, 1)) attach_case_disc(matching_disc(*second, selection->paths.front()));
                submit_trial();
            }
        } catch (const std::exception& error) {
            report(error);
            if (selection->purpose == FileSelection::save_case || selection->purpose == FileSelection::load_case ||
                selection->purpose == FileSelection::resume_disc) {
#ifndef IN1D_STORY_TEST
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, selection->purpose == FileSelection::save_case ?
                    "Could not save case" : "Could not load case", error.what(), window_.get());
#endif
            } else if (!cancelled && !pending_) {
                choose_disc(selection->purpose, selection->number, selection->choices, true);
            }
        }
        if (panel_pause_ && !pending_) close_panel();
    }

    void clear_movie()
    {
        video_filter_.reset_history();
        composite_.reset();
        movie_over_scene_ = false;
        movie_kind_ = cue::MovieKind::standard;
        movie_audio_bytes_ = 0;
        video_delay_ = 0;
#ifdef IN1D_STORY_TEST
        test_presentations_ = 0;
#endif
        audio_.reset();
        movie_.reset();
        texture_.reset();
        original_frame_ = {};
        prepared_frame_.rgba.clear();
        frames_.clear();
        movie_path_.clear();
        movie_composition_.reset();
        paused_at_ = 0;
        shown_time_ = 0;
        end_ = playing_ = false;
    }

    void fill()
    {
        constexpr auto audio_ahead = cue::audio_rate * cue::audio_channels * sizeof(float) / 3;
        // A QuickTime audio packet can cover almost a second. After a slow
        // GPU frame, read far enough to let present_frames pick the newest
        // due image even if the audio queue already satisfies its threshold.
        const bool catch_up = playing_ && video_filter_.neural();
        const double due = catch_up ? playhead() - video_delay_ : 0.;
        while (!end_ && frames_.size() < 8 &&
               (frames_.empty() || (catch_up && frames_.back().seconds < due) || !audio_ ||
                SDL_GetAudioStreamQueued(audio_.get()) < static_cast<int>(audio_ahead))) {
            samples_.clear();
            end_ = !movie_->advance(frames_, samples_);
            if (audio_ && !samples_.empty()) {
                constexpr auto limit = static_cast<std::size_t>(std::numeric_limits<int>::max());
                if (samples_.size() > limit / sizeof(float)) throw std::runtime_error("Movie audio packet is too large");
                check(SDL_PutAudioStreamData(audio_.get(), samples_.data(), static_cast<int>(samples_.size() * sizeof(float))),
                    "Could not queue movie audio");
                movie_audio_bytes_ += samples_.size() * sizeof(float);
            }
            if (end_ && audio_) check(SDL_FlushAudioStream(audio_.get()), "Could not finish movie audio");
        }
    }

    void upload(cue::VideoFrame frame)
    {
        original_frame_ = std::move(frame);
        if (!prepared_frame_.rgba.empty() && prepared_frame_.seconds == original_frame_.seconds) {
            update_texture(prepared_frame_);
            prepared_frame_.rgba.clear();
        } else {
            refresh_video();
        }
    }

    void refresh_video()
    {
        // A filter change must also invalidate the next queued image.
        prepared_frame_.rgba.clear();
        const auto& image = filter_frame(original_frame_, false);
        update_texture(image);
        prepared_frame_.rgba.clear();
    }

    const cue::VideoFrame& filter_frame(const cue::VideoFrame& source, bool prepare)
    {
        const auto& image = video_filter_.apply(source, movie_kind_);
        const bool composite = video_filter_.mode() == cue::VideoMode::remastered &&
            movie_over_scene_ && background_ && scene_layers_.empty() &&
            aperture_.w == source.width && aperture_.h == source.height;
#ifdef IN1D_STORY_TEST
        test_composited_ = false;
#endif
        if (!composite && !prepare) return image;
        // This is the player's copy. Opacity must never enter neural history,
        // the disc frame used on a mode switch, or the artwork cache.
        prepared_frame_ = image;
        if (composite) {
            [[maybe_unused]] const bool applied = composite_.apply(background_.source(), aperture_.x, aperture_.y,
                source, prepared_frame_, video_filter_.before_character());
#ifdef IN1D_STORY_TEST
            test_composited_ = applied;
#endif
        }
        return prepared_frame_;
    }

    void update_texture(const cue::VideoFrame& frame)
    {
        if (!texture_ || texture_->w != frame.width || texture_->h != frame.height) {
            texture_.reset(SDL_CreateTexture(renderer_.get(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, frame.width, frame.height));
            check(texture_ != nullptr, "Could not create the movie texture");
            check(SDL_SetTextureScaleMode(texture_.get(), SDL_SCALEMODE_LINEAR), "Could not configure movie scaling");
            if (movie_over_scene_)
                check(SDL_SetTextureBlendMode(texture_.get(), SDL_BLENDMODE_BLEND), "Could not blend the movie");
        }
        check(SDL_UpdateTexture(texture_.get(), nullptr, frame.rgba.data(), frame.width * 4), "Could not upload the movie frame");
        shown_time_ = frame.seconds;
    }

    double playhead() const
    {
        return paused_at_ + (playing_ ? static_cast<double>(SDL_GetTicksNS() - clock_) / 1e9 : 0);
    }

    void set_playing(bool play)
    {
        if (playing_ == play) return;
        // Restore a new backdrop once, before starting the movie clock. The
        // first OpenGL shader compilation can take several frame intervals.
        if (play && video_filter_.mode() == cue::VideoMode::remastered) {
            if (background_) artwork_.texture(background_);
            for (const auto& layer : scene_layers_) artwork_.texture(layer.texture);
            if (!texture_ && !background_ && scene_layers_.empty())
                for (const auto& layer : story_layers_) story_texture(layer);
        }
        paused_at_ = playhead();
        clock_ = SDL_GetTicksNS();
        playing_ = play;
        if (audio_) check(playing_ ? SDL_ResumeAudioStreamDevice(audio_.get()) : SDL_PauseAudioStreamDevice(audio_.get()), "Could not update audio playback");
        if (music_) {
            auto* output = music_->output.get();
            check(playing_ ? SDL_ResumeAudioStreamDevice(output) : SDL_PauseAudioStreamDevice(output), "Could not update MIDI playback");
            SDL_LogDebug(SDL_LOG_CATEGORY_INPUT, "Scene MIDI playback %s", playing_ ? "resumed" : "paused");
        }
        SDL_LogDebug(SDL_LOG_CATEGORY_INPUT, "Movie playback %s", playing_ ? "resumed" : "paused");
    }

    bool playing_question_prompt() const
    {
        return interview_ && interview_->turn && !interview_->turn->showing_answer;
    }

    bool audio_finished() const
    {
        return !audio_ || SDL_GetAudioStreamQueued(audio_.get()) <= 0;
    }

    bool movie_finished() const
    {
        return !movie_ || (end_ && frames_.empty() && audio_finished() && playhead() >= movie_->duration());
    }

    bool scene_wait_finished(const SceneSequence& sequence, double now) const
    {
        const auto narration_finished = [&] {
            return !sequence.narration_end || (now >= *sequence.narration_end && audio_finished());
        };
        const auto& step = sequence.cues[sequence.current].step;
        switch (step.wait) {
        case mohawk::SceneWait::movie: return movie_finished();
        case mohawk::SceneWait::narration: return narration_finished();
        case mohawk::SceneWait::timer: return now >= sequence.deadline;
        case mohawk::SceneWait::media: {
            const bool preview_soundtrack = showing_asset_preview() && sequence.current + 1 == sequence.cues.size() &&
                step.midi && *step.midi != 0 && !step.movie && !step.narration;
            const bool music_finished = !music_ || (music_->end && SDL_GetAudioStreamQueued(music_->output.get()) <= 0);
            return movie_finished() && narration_finished() && (!preview_soundtrack || music_finished);
        }
        }
        throw std::runtime_error("Unknown scene wait");
    }

    // Audio hardware and the game clock can run at slightly different rates.
    // Follow the movie stream's input consumption, which SDL reports in
    // blocks. Smooth the difference and limit each tick to a 1 ms change.
    // Keep the last estimate as audio drains. Scene timers, MIDI, prompts
    // and movies without a soundtrack continue using the game clock.
    double video_time(double now)
    {
        if (!video_filter_.neural() || !movie_ || !audio_ || !movie_audio_bytes_) return now;
        const int queued = SDL_GetAudioStreamQueued(audio_.get());
        if (queued > 0 && static_cast<std::size_t>(queued) <= movie_audio_bytes_) {
            constexpr double bytes_per_second = cue::audio_rate * cue::audio_channels * sizeof(float);
            const double sound = (double(movie_audio_bytes_) - queued) / bytes_per_second;
            const double step = std::clamp((now - sound - video_delay_) * .04, -.001, .001);
            video_delay_ = std::clamp(video_delay_ + step, -.25, .25);
        }
        return std::max(0., now - video_delay_);
    }

    static constexpr double preparation_window = .075;

    void present_frames(double now)
    {
        // At 15 fps a short delay can make two pictures due together.
        // Preserve the first for one tick when it is less than 1.5 frames
        // late. A larger backlog still jumps to the latest due picture.
        const bool keep_pair = video_filter_.neural() &&
            frames_.size() >= 2 && frames_[0].seconds < frames_[1].seconds &&
            frames_[1].seconds <= now && now - frames_[0].seconds < .100 &&
            (frames_.size() == 2 || frames_[2].seconds > now);
        std::optional<cue::VideoFrame> newest;
        while (!frames_.empty() && frames_.front().seconds <= now) {
#ifdef IN1D_STORY_TEST
            ++test_presentations_;
#endif
            if (newest) prepared_frame_.rgba.clear();
            newest = std::move(frames_.front());
            frames_.pop_front();
            if (keep_pair) break;
        }
        if (newest) {
            upload(std::move(*newest));
        } else if (playing_ && !frames_.empty() && prepared_frame_.rgba.empty() &&
                   video_filter_.neural() && frames_.front().seconds - now <= preparation_window) {
            // Use an idle tick to filter at most one upcoming frame. Keep the
            // current texture and timestamp until that frame is actually due.
            filter_frame(frames_.front(), true);
        }
    }

    void playback()
    {
        queue_scene_music();
        if (playing_question_prompt()) {
            if (playhead() >= interview_->turn->prompt_seconds && audio_finished()) {
                show_interview_answer();
            }
            return;
        }
        if (movie_) fill();
        const auto now = playhead();
        present_frames(video_time(now));
        if (scene_sequence_) {
            if (scene_sequence_->cutaway_at && now >= *scene_sequence_->cutaway_at)
                show_prompt_pose(*scene_sequence_);
            if (scene_wait_finished(*scene_sequence_, now)) advance_scene();
        } else if (movie_ && movie_finished()) {
            set_playing(false);
            if (office_open_ && !interview_ && office_->collection && history_.recordings.insert(movie_path_).second) {
                std::clog << "Office recording complete | " << movie_path_ << '\n';
            }
            if (story_visible() && !tapes_left_.empty()) {
                const auto next = tapes_left_.front();
                tapes_left_.pop_front();
                open_movie(next);
                return;
            }
            status_ = "Playback finished";
        }
    }

    void check_gpu()
    {
        const auto choice = cue::choose_gpu(devices_, active_gpu_);
        const auto renderer = video_filter_.renderer_name();
        if (gpu_warning_ || !choice.index || !cue::gpu_mismatch(devices_[choice.index-1], renderer)) return;
        gpu_warning_ = true;
        const std::string warning = "Requested " + devices_[choice.index-1].name +
            ".\nThe graphics driver is using " + std::string(renderer) + ".\n\n"
            "Open Settings (F10) to review the graphics preference.";
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "%s", warning.c_str());
        if (!(SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_HIDDEN))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Graphics processor", warning.c_str(), window_.get());
    }

    void change_mode(cue::VideoMode mode)
    {
        if (mode == video_filter_.mode()) return;
        video_delay_ = 0;
        composite_.reset();
        video_filter_.select(mode);
        check_gpu();
        if (texture_) refresh_video();
    }

    void save_settings()
    {
        if (!settings_.save(settings_file_))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Settings",
                "Could not save your settings. Check the game preferences folder.", window_.get());
    }

    void switch_filter(const cue::FilterChoice& choice)
    {
        close_menu();
        // Keep the movie clock and audio together while a new filter initializes.
        const bool resume = playing_ && choice.mode != video_filter_.mode();
        if (resume) set_playing(false);
        try {
            change_mode(choice.mode);
            settings_.video = choice.mode; // Keep a requested neural mode even if it falls back to Soft.
            save_settings();
        } catch (...) {
            if (resume) set_playing(true);
            throw;
        }
        if (resume) set_playing(true);
        filter_notice_ = choice.label;
        if (video_filter_.mode() != choice.mode) filter_notice_ += " unavailable. Using Soft.";
        filter_notice_until_ = 0;
    }

    void close_panel()
    {
        achievement_panel_.reset();
        const auto pause = *panel_pause_;
        panel_pause_.reset();
        if (title_) title_deadline_ += SDL_GetTicks() - pause.opened;
        if (pause.music_only) SDL_ResumeAudioStreamDevice(music_->output.get());
        if (pause.playing) set_playing(true);
        hovered_tab_ = -1;
    }

    std::string_view shortcut_tip() const
    {
        if (!story_visible()) return story_ ? "Press F2 to return to the case." : "Open Disc 1 to begin a case.";
        if (title_) return "S plays the intro, L loads a case and Q quits.";
        if (document_ready()) return "Scroll with Page Up, Page Down, Home or End.";
        if (story_playing() && !story_->previewing) return "Click the picture to skip the current part.";
        if (active_tape()) return "Press Esc to stop the recording.";
        if (story_->game.phase == story::Phase::prediction) return "Click the speaker icon to preview a prediction.";
        if (story_->game.active >= 0 && !story_->list) return "Click the speaker icon to preview a question.";
        return "Save with a new name to keep both versions.";
    }

    void edit_settings(disc::Image* first)
    {
        cue::SettingsDraft draft{settings_, !settings_.gpu.empty()};
        if (draft.values.gpu.empty()) draft.values.gpu = active_gpu_;
        draft.values.video = video_filter_.mode();
        const auto prior = cue::window_mode(window_.get());
        draft.values.display = prior;
        const auto response = cue::settings_window(window_.get(), devices_, draft, active_gpu_,
                                                   &video_filter_, first, [this] { render(); });
        if (response == cue::DialogResult::quit) running_ = false;
        if (response != cue::DialogResult::apply) return;
        if (draft.values.display != prior || draft.monitor_selected)
            draft.values.display = cue::apply_display(window_.get(), draft.values.display, draft.values.monitor);
        if (prior != cue::DisplayMode::windowed) last_fullscreen_ = prior;
        if (draft.video_selected) change_mode(draft.values.video);
        else draft.values.video = settings_.video; // Preserve a fallback or one-session override.
        if (!draft.remember) draft.values.gpu.clear();
        if (draft.values.layout != settings_.layout) {
            if (story_) story_->reset_focus();
            fit_default_window(draft.values.layout);
        }
        settings_ = draft.values;
        save_settings();
    }

    void open_panel(Action command)
    {
        if (pending_) return;
        filter_notice_.clear();
        if (office_) office_->scroll_press.reset();
        if (story_) story_->mouse = {-1,-1};
        hovered_tab_ = -1;
        panel_pause_ = PanelPause{SDL_GetTicks(), playing_, !playing_ && music_ && !SDL_AudioStreamDevicePaused(music_->output.get())};
        try {
            if (playing_) set_playing(false);
            if (panel_pause_->music_only) SDL_PauseAudioStreamDevice(music_->output.get());
            if (command == Action::save_case || command == Action::resume_case) {
                choose_case(command == Action::save_case);
                return;
            }
            auto* first = find_disc(media_, 1);
            auto* image = first ? &first->image : nullptr;
            if (command == Action::achievements) {
                // Remembered launches open just Disc 1. Read the other disc's
                // portraits without attaching it to the case or opening a picker.
                auto* second = find_disc(media_, 2);
                std::unique_ptr<DiscMedia> extra;
                if (first && story_ && !second) {
                    extra = locate_other_disc(*first);
                    second = extra.get();
                }
                achievement_panel_.emplace(renderer_.get(), story_ ? &*story_ : nullptr, achievements_,
                                           image, second ? &second->image : nullptr, canvas_.x);
                if (!achievement_notice_.empty() && SDL_GetTicks() < notice_until_)
                    achievement_panel_->select(*achievement_notice_.rbegin());
                achievement_notice_.clear();
                return;
            }
            if (command == Action::shortcuts) {
                const auto response = cue::shortcuts_window(window_.get(), image, shortcut_tip(), [this] { render(); });
                if (response == cue::DialogResult::quit) running_ = false;
            } else edit_settings(image);
        } catch (...) {
            close_panel();
            throw;
        }
        close_panel();
    }

    void action(Action command)
    {
        close_menu();
        if (story_ && story_action(command)) return;
        switch (command) {
        case Action::open_disc: choose_disc(); break;
        case Action::new_case:
            if (find_disc(media_, 1)) new_case();
            else choose_disc();
            break;
        case Action::save_case:
            if (!office_ && !interview_ && !verdict_) throw std::runtime_error("Open the office or courtroom before saving a case");
            if (case_file_.empty()) open_panel(command);
            else save_case(case_file_);
            break;
        case Action::resume_case:
            if (case_file_.empty()) open_panel(command);
            else resume_case();
            break;
        case Action::browse: case Action::browse_tapes:
            browsing_tapes_ = command == Action::browse_tapes;
            if (!browsing_tapes_ && media_.size() == 1 && media_.front()->number == 1 && !disc_paths_.second.empty()) {
                if (auto other = locate_other_disc(*media_.front())) attach_case_disc(std::move(other));
            }
            if (catalog().empty()) {
                browsing_tapes_ = false;
                status_ = "No matching movies on this disc";
                break;
            }
            if (office_open_ || interview_ || scene_sequence_) {
                close_office_preview();
                office_open_ = false;
            } else {
                set_playing(false);
            }
            browsing_ = true;
            selection_ = scroll_ = 0;
            break;
        case Action::quit: running_ = false; break;
        case Action::settings: case Action::achievements: case Action::shortcuts: open_panel(command); break;
        case Action::play_pause:
            if (scene_sequence_ || (interview_ && interview_->turn)) {
                set_playing(!playing_);
                break;
            }
            if (!movie_) break;
            browsing_ = false;
            if (end_ && frames_.empty() && !playing_) open_movie(movie_path_, false, movie_composition_);
            else set_playing(!playing_);
            break;
        case Action::restart:
            if (scene_sequence_) {
                auto& sequence = *scene_sequence_;
                const auto& step = sequence.cues[sequence.current].step;
                if (showing_asset_preview() || showing_verdict()) {
                    clear_movie();
                    stop_scene_music();
                    background_.reset();
                    scene_layers_.clear();
                    sequence.current = 0;
                    sequence.media_start.reset();
                    sequence.narration_end.reset();
                } else if (!step.movie && !step.narration && step.wait != mohawk::SceneWait::timer && sequence.media_start) {
                    sequence.current = *sequence.media_start;
                }
                show_scene_cue();
            } else if (playing_question_prompt()) {
                ask_interview_question(interview_->questions[selection_]);
            } else if (movie_) {
                open_movie(movie_path_, false, movie_composition_);
            }
            break;
        case Action::office: case Action::interviews:
            if (verdict_) status_ = "Start a new case from the verdict screen to investigate again";
            else if (command == Action::office) show_office();
            else show_interviews(mohawk::InterviewLocation::office);
            break;
        case Action::courtroom:
            if (verdict_) show_trial_result();
            else show_interviews(mohawk::InterviewLocation::courtroom);
            break;
        case Action::fullscreen: {
            const auto prior = cue::window_mode(window_.get());
            if (prior != cue::DisplayMode::windowed) last_fullscreen_ = prior;
            const auto next = prior == cue::DisplayMode::windowed ? last_fullscreen_ : cue::DisplayMode::windowed;
            settings_.display = cue::apply_display(window_.get(), next, settings_.monitor);
            settings_.save(settings_file_);
            break;
        }
        }
    }

    void fit_default_window(cue::Layout layout)
    {
        // Preserve manually resized, maximized and fullscreen windows.
        if (SDL_GetWindowFlags(window_.get()) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIDDEN))
            return;
        int w, h;
        if (!SDL_GetWindowSize(window_.get(),&w,&h) || w!=960) return;
        const bool classic = layout==cue::Layout::classic;
        if (h == (classic ? 540 : 780)) SDL_SetWindowSize(window_.get(),960,classic ? 780 : 540);
    }

    SDL_FRect settings_tab() const
    {
        if (!story_layout_ || canvas_.x==640) return settings_button;
        return {float(canvas_.x)-214,0,209,menu_height};
    }

    SDL_FRect menu_area(int index) const
    {
        auto area = menus[index].tab;
        if (story_layout_ && canvas_.x!=640) area.x += 44;
        return area;
    }

    SDL_FRect dropdown(int index) const
    {
        return {menu_area(index).x, menu_height, menus[index].dropdown_width,
                menu_row_height * static_cast<float>(menus[index].items.size()) + 2*menu_padding};
    }

    int menu_tab(float x, float y) const
    {
        for (int i = 0; i < int(menus.size()); ++i)
            if (contains(menu_area(i), x, y)) return i;
        return -1;
    }

    int menu_item(float x, float y) const
    {
        if (menu_ < 0) return -1;
        const auto box = dropdown(menu_);
        if (!contains(box, x, y) || y < box.y+menu_padding || y >= box.y+box.h-menu_padding) return -1;
        return static_cast<int>((y-box.y-menu_padding) / menu_row_height);
    }

    void close_menu()
    {
        menu_ = menu_row_ = -1;
    }

    void point_menu(float x, float y)
    {
        hovered_tab_ = menu_tab(x, y);
        if (contains(settings_tab(), x, y)) hovered_tab_ = int(menus.size());
        if (menu_ < 0) return;
        if (hovered_tab_ >= 0 && hovered_tab_ < int(menus.size())) menu_ = hovered_tab_;
        menu_row_ = menu_item(x, y);
    }

    bool menu_key(const SDL_KeyboardEvent& event)
    {
        if (event.mod & SDL_KMOD_ALT) {
            const int tab = event.key == SDLK_F ? 0 : event.key == SDLK_P ? 1 : event.key == SDLK_V ? 2 : -1;
            if (tab >= 0) {
                menu_ = tab;
                menu_row_ = 0;
                hovered_tab_ = -1;
                return true;
            }
        }
        if (menu_ < 0) return false;
        const auto items = menus[menu_].items;
        const int count = int(items.size());
        switch (event.key) {
        case SDLK_ESCAPE: close_menu(); break;
        case SDLK_LEFT: case SDLK_RIGHT: {
            const int n = int(menus.size());
            menu_ = (menu_ + n + (event.key == SDLK_LEFT ? -1 : 1)) % n;
            menu_row_ = 0;
            break;
        }
        case SDLK_UP: menu_row_ = (std::max(0, menu_row_) + count-1) % count; break;
        case SDLK_DOWN: menu_row_ = (menu_row_ + 1) % count; break;
        case SDLK_HOME: menu_row_ = 0; break;
        case SDLK_END: menu_row_ = count-1; break;
        case SDLK_SPACE: case SDLK_RETURN: case SDLK_KP_ENTER:
            if (menu_row_ >= 0) action(items[menu_row_].action);
            else menu_row_ = 0;
            break;
        default: return false;
        }
        hovered_tab_ = -1;
        return true;
    }

    const std::vector<std::string>& catalog() const { return browsing_tapes_ ? tape_names_ : movies_; }

    void click(float x, float y)
    {
        if (contains(settings_tab(), x, y)) { action(Action::settings); return; }
        if (const int tab = menu_tab(x, y); tab >= 0) {
            menu_ = menu_ == tab ? -1 : tab;
            menu_row_ = -1;
            return;
        }
        if (menu_ >= 0) {
            const int row = menu_item(x, y);
            if (row >= 0) action(menus[menu_].items[row].action);
            else close_menu();
            return;
        }
        if (story_visible()) {
            if (!achievement_notice_.empty() && SDL_GetTicks() < notice_until_ && contains(notice_area_, x, y)) {
                action(Action::achievements);
                return;
            }
            const SDL_FRect picture = wide_.width ? wide_.picture : SDL_FRect{0,40,640,480};
            const int index = story_->hit(x, y);
            if (index >= 0) story_button(story_->buttons.at(index));
            else if (story_playing() && contains(picture, x, y)) interrupt_story_asset();
            else if (active_tape() && contains(picture, x, y)) interrupt_tape();
            return;
        }
        if (showing_trial_opening()) {
            if (contains(preview_back, x, y)) show_interviews(mohawk::InterviewLocation::courtroom);
            return;
        }
        if (showing_verdict()) {
            if (contains(preview_back, x, y)) finish_verdict();
            return;
        }
        if (on_verdict_screen()) {
            if (contains(replay_verdict_button, x, y)) replay_verdict();
            else if (contains(new_case_button, x, y)) new_case();
            return;
        }
        if (closing_) {
            if (contains(preview_back, x, y)) { closing_.reset(); status_.clear(); }
            else if (contains(submit_case_button, x, y)) submit_trial();
            return;
        }
        if (interview_) { click_interview(x, y); return; }
        if (office_open_) { click_office(x, y); return; }
        if (browsing_ && contains(stage, x, y) && y >= stage.y + 20) {
            const auto row = static_cast<int>((y - stage.y - 20) / row_height);
            const auto item = scroll_ + row;
            if (row < visible_movies && item < static_cast<int>(catalog().size())) {
                selection_ = item;
                open_movie(catalog()[selection_]);
            }
        }
    }

    void move_selection(int delta)
    {
        if (showing_trial_opening() || closing_ || (interview_ && interview_->turn)) return;
        int length = 0;
        int visible = visible_movies;
        if (interview_) {
            length = interview_->rows();
            visible = visible_interview_rows;
        } else if (office_open_) {
            length = office_->rows();
            visible = visible_office_rows;
        } else if (browsing_) {
            length = static_cast<int>(catalog().size());
        }
        if (!length) return;
        selection_ = std::clamp(selection_ + delta, 0, length - 1);
        if (selection_ < scroll_) scroll_ = selection_;
        if (selection_ >= scroll_ + visible) scroll_ = selection_ - visible + 1;
    }

    void move_in_view(int direction, bool page)
    {
        if (office_open_ && office_->document) {
            if (story_) {
                const auto bar = document_bar();
                office_->document_y = float(bar.offset(bar.position + direction * (page ? bar.layout.page : 1)));
            } else scroll_document(direction * (page ? document_view_height() * 0.9f : 28.0f));
        } else {
            const auto visible = interview_ ? visible_interview_rows : (office_open_ ? visible_office_rows : visible_movies);
            move_selection(direction * (page ? visible : 1));
        }
    }

    void key(const SDL_KeyboardEvent& event)
    {
        if (event.repeat && !(document_ready() && document_key(event.key))) return;
        if (const auto filter = cue::filter_shortcut(event.key, event.mod)) {
            switch_filter(cue::filter_choices[*filter]);
            return;
        }
        if (event.key == SDLK_F1) { action(Action::shortcuts); return; }
        if (event.key == SDLK_F10) { action(Action::settings); return; }
        if ((event.mod & SDL_KMOD_CTRL) && event.key == SDLK_O) { action(Action::open_disc); return; }
        if ((event.mod & SDL_KMOD_CTRL) && event.key == SDLK_N) { action(Action::new_case); return; }
        if ((event.mod & SDL_KMOD_CTRL) && event.key == SDLK_S) { action(Action::save_case); return; }
        if ((event.mod & SDL_KMOD_CTRL) && event.key == SDLK_L) { action(Action::resume_case); return; }
        if ((event.mod & SDL_KMOD_CTRL) && event.key == SDLK_T) { action(Action::browse_tapes); return; }
        if (menu_key(event)) return;
        if (menu_ >= 0) close_menu();
        if (story_visible()) {
            story_key(event.key);
            return;
        }
        switch (event.key) {
        case SDLK_ESCAPE:
            if (showing_asset_preview()) close_asset_preview();
            else if (showing_trial_opening()) close_office_preview();
            else if (showing_verdict()) finish_verdict();
            else if (closing_) { closing_.reset(); status_.clear(); }
            else if (interview_) back_from_interview();
            else if (office_open_ && !office_->detail.empty()) close_office_preview();
            else if (office_open_ && office_->collection) set_office_shelf(office_->shelf);
            else if (movie_) browsing_ = false;
            break;
        case SDLK_F2: action(Action::office); break;
        case SDLK_F3: action(Action::interviews); break;
        case SDLK_F4: action(Action::courtroom); break;
        case SDLK_F11: action(Action::fullscreen); break;
        case SDLK_C: if (!closing_) open_case_review(); break;
        case SDLK_N: if (on_verdict_screen()) new_case(); break;
        case SDLK_1: if (office_open_ && !closing_) set_office_shelf(OfficeShelf::witnesses); break;
        case SDLK_2: if (office_open_ && !closing_) set_office_shelf(OfficeShelf::tapes); break;
        case SDLK_3: if (office_open_ && !closing_) set_office_shelf(OfficeShelf::documents); break;
        case SDLK_M: action(Action::browse); break;
        case SDLK_T:
            if (office_open_ && !closing_) set_office_shelf(OfficeShelf::tapes);
            else if (!closing_) action(Action::browse_tapes);
            break;
        case SDLK_R: action(Action::restart); break;
        case SDLK_SPACE: action(Action::play_pause); break;
        case SDLK_UP: move_in_view(-1, false); break;
        case SDLK_DOWN: move_in_view(1, false); break;
        case SDLK_PAGEUP: move_in_view(-1, true); break;
        case SDLK_PAGEDOWN: move_in_view(1, true); break;
        case SDLK_RETURN:
            if (showing_trial_opening() || showing_verdict()) break;
            if (on_verdict_screen()) replay_verdict();
            else if (closing_) submit_trial();
            else if (interview_) open_interview_row(selection_);
            else if (office_open_) open_office_row(selection_);
            else if (browsing_) open_movie(catalog()[selection_]);
            break;
        default: break;
        }
    }

    void handle(SDL_Event& event)
    {
        try {
            // Some native dialogs leave the parent window interactive.
            if (pending_ && event.type != SDL_EVENT_QUIT && event.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED) return;
            if (achievement_panel_ && event.type != SDL_EVENT_QUIT && event.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (!achievement_panel_->handle(event)) close_panel();
                return;
            }
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running_ = false; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                close_menu();
                if (office_) office_->scroll_press.reset();
                [[fallthrough]];
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                hovered_tab_ = menu_row_ = -1;
                if (story_) story_->mouse = {-1, -1};
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (!SDL_ConvertEventToRenderCoordinates(renderer_.get(), &event)) break;
                point_menu(event.motion.x, event.motion.y);
                if (story_visible()) {
                    story_->mouse = menu_ >= 0 ? SDL_FPoint{-1,-1} : SDL_FPoint{event.motion.x, event.motion.y};
                    story_->focus = -1;
                    if (document_ready() && office_->scroll_press && !office_->scroll_press->steps)
                        office_->document_y = float(document_bar().drag(event.motion.y - office_->scroll_press->grab_y));
                }
                break;
            case SDL_EVENT_KEY_DOWN: key(event.key); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_LEFT && document_ready() &&
                    SDL_ConvertEventToRenderCoordinates(renderer_.get(), &event))
                    press_document({event.button.x, event.button.y});
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button != SDL_BUTTON_LEFT) break;
                if (!SDL_ConvertEventToRenderCoordinates(renderer_.get(), &event)) break;
                if (office_ && office_->scroll_press) office_->scroll_press.reset();
                else click(event.button.x, event.button.y);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (event.wheel.y != 0 && menu_ < 0) {
                    const auto y = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
                    if (office_open_ && office_->document) {
                        if (!story_) scroll_document(-y * 52.0f);
                        else if (document_ready()) move_in_view(y > 0 ? -1 : 1, false);
                    }
                    else if (story_visible()) story_->move(y > 0 ? -1 : 1);
                    else move_selection(y > 0 ? -3 : 3);
                }
                break;
            default: break;
            }
        } catch (const std::exception& error) {
            report(error);
        }
    }

    void color(SDL_Color rgb)
    {
        check(SDL_SetRenderDrawColor(renderer_.get(), rgb.r, rgb.g, rgb.b, rgb.a), "Could not set the drawing color");
    }

    void fill_rect(const SDL_FRect& box, SDL_Color rgb)
    {
        color(rgb);
        check(SDL_RenderFillRect(renderer_.get(), &box), "Could not draw the playback controls");
    }

    void text(float x, float y, std::string_view value, SDL_Color rgb = {226, 232, 240, 255})
    {
        color(rgb);
        const std::string label(value.substr(0, 93));
        check(SDL_RenderDebugText(renderer_.get(), x, y, label.c_str()), "Could not draw the playback labels");
    }

    void render_fitted(SDL_Texture* texture, const SDL_FRect& bounds)
    {
        const auto destination = story::fit(texture->w, texture->h, bounds);
        check(SDL_RenderTexture(renderer_.get(), texture, nullptr, &destination), "Could not draw the artwork");
    }

    void draw_case_button(const SDL_FRect& box, std::string_view label, bool enabled = true)
    {
        fill_rect(box, enabled ? SDL_Color{48, 71, 84, 255} : SDL_Color{37, 43, 53, 255});
        text(box.x + (box.w - label.size() * 8) / 2, box.y + (box.h - 8) / 2, label,
            enabled ? SDL_Color{240, 246, 250, 255} : SDL_Color{148, 159, 172, 255});
    }

    void render_case_score(const courtroom::Score& score)
    {
        const SDL_FRect panel{32, 98, 355, 350};
        fill_rect(panel, {25, 37, 49, 255});
        text(52, 123, "Case score");
        text(248, 123, std::to_string(score.total()) + " / 100", {249, 196, 129, 255});
        const std::pair<std::string_view, int> points[] = {
            {"Courtroom witnesses", score.witness_points},
            {"Courtroom topics", score.topic_points},
            {"Additional testimony", score.additional_points},
            {"Documents reviewed", score.document_points},
            {"Recordings and interviews", score.research_points},
        };
        constexpr int limits[]{48, 24, 8, 12, 8};
        for (std::size_t row = 0; row < std::size(points); ++row) {
            const auto y = 171 + 52 * static_cast<float>(row);
            text(52, y, points[row].first);
            text(296, y, std::to_string(points[row].second) + " / " + std::to_string(limits[row]), {166, 190, 211, 255});
        }
    }

    void render_case_review()
    {
        text(32, 67, "Closing arguments");
        draw_case_button(preview_back, "Back");
        render_case_score(*closing_);
        if (closing_->can_submit()) {
            text(424, 127, "Ready to submit your case");
            text(424, 154, "The verdict uses the record shown here.");
            text(424, 174, "Go back to add evidence or testimony.");
        } else {
            text(424, 127, "Testimony needed");
            text(424, 154, "Finish at least one answer in court.");
        }
        text(424, 228, "Grand theft evidence");
        text(424, 255, "Art Theft witnesses    " + std::to_string(std::min(closing_->theft_witnesses, 2)) + " / 2");
        text(424, 278, closing_->gallery_plan_reviewed ? "Gallery floor plan reviewed" : "Review the gallery floor plan");
        draw_case_button(submit_case_button, "Submit to jury", closing_->can_submit());
    }

    void render_trial_result()
    {
        text(32, 67, verdict_->position.viewed ? "Case closed" : "Verdict ready");
        render_case_score(verdict_->score);
        if (verdict_->position.viewed) {
            text(424, 126, "Grand theft");
            text(424, 150, verdict_->score.theft_proven() ? "Guilty" : "Not guilty", {249, 196, 129, 255});
            text(424, 200, "Murder charge");
            text(424, 224, courtroom::homicide_outcome(verdict_->position.homicide_asset).label, {249, 196, 129, 255});
        } else {
            text(424, 127, "The case has been submitted.");
            text(424, 154, "Play the verdict when you're ready.");
        }
        draw_case_button(new_case_button, "New case");
        draw_case_button(replay_verdict_button, verdict_->position.viewed ? "Replay verdict" : "Play verdict");
    }

    void render_video(const SDL_FRect& bounds)
    {
        const bool positioned = !scene_layers_.empty();
        if (!positioned && !background_) {
            if (texture_) render_fitted(texture_.get(), bounds);
            return;
        }

        const SDL_Rect canvas{0, 0, positioned ? scene_layer_size_.x : background_->w,
            positioned ? scene_layer_size_.y : background_->h};
        const auto scene = story::fit(canvas.w, canvas.h, bounds);
        const auto scale = scene.w / canvas.w;
        const auto place = [&](const SDL_Rect& area) -> SDL_FRect {
            return {scene.x + area.x * scale, scene.y + area.y * scale, area.w * scale, area.h * scale};
        };
        if (positioned) {
            fill_rect(scene, {0, 0, 0, 255});
            for (const auto& layer : scene_layers_) {
                const auto destination = place(layer.position);
                check(artwork_.draw(layer.texture, nullptr, destination), "Could not draw the scene layer");
            }
        } else {
            check(artwork_.draw(background_, nullptr, scene), "Could not draw the scene");
        }

        SDL_Rect visible;
        if (!texture_ || !SDL_GetRectIntersection(&aperture_, &canvas, &visible)) return;
        const auto source = cover_source(texture_->w, texture_->h, place(aperture_));
        const auto pixels_per_x = source.w / aperture_.w;
        const auto pixels_per_y = source.h / aperture_.h;
        const SDL_FRect clipped_source{
            source.x + (visible.x - aperture_.x) * pixels_per_x,
            source.y + (visible.y - aperture_.y) * pixels_per_y,
            visible.w * pixels_per_x,
            visible.h * pixels_per_y,
        };
        const auto destination = place(visible);
        check(SDL_RenderTexture(renderer_.get(), texture_.get(), &clipped_source, &destination), "Could not draw the movie in the scene");
    }

    void render_document()
    {
        const auto& document = *office_->document;
        const auto visible = document_view_height();
        const SDL_FRect source{0, office_->document_y, static_cast<float>(document.w), visible};
        if (story_) {
            const auto bar = document_bar();
            const SDL_FRect dest = wide_.width ? wide_.picture : SDL_FRect{float(bar.layout.center_x - document.w / 2),
                40.f + bar.layout.center_y - int(visible) / 2, source.w, visible};
            check(artwork_.draw(office_->document, &source, dest), "Could not draw the document");
            if (!bar.steps) return;
            const auto control = [&](story::Id id, const SDL_FRect& area) {
                const bool hot = SDL_PointInRectFloat(&story_->mouse, &area) ||
                    (id == 121 && office_->scroll_press && !office_->scroll_press->steps);
                story_->draw(hot ? id + 1 : id, area.x, area.y);
            };
            if (wide_.width) story_->draw(120, bar.track);
            else story_->draw(120, bar.track.x, bar.track.y);
            control(123, bar.up);
            control(125, bar.down);
            control(121, bar.thumb);
            return;
        }
        const auto scale = document_scale();
        const auto width = document.w * scale;
        const auto height = visible * scale;
        const auto bounds = office_preview;
        const SDL_FRect destination{bounds.x + (bounds.w - width) / 2,
            bounds.y + (bounds.h - height) / 2, width, height};
        check(artwork_.draw(office_->document, &source, destination), "Could not draw the document");

        if (visible < document.h) {
            const SDL_FRect track{bounds.x + bounds.w - 5, bounds.y, 4, bounds.h};
            const SDL_FRect thumb{track.x, track.y + track.h * office_->document_y / document.h,
                track.w, track.h * visible / document.h};
            fill_rect(track, {34, 46, 58, 255});
            fill_rect(thumb, {154, 179, 197, 255});
        }
    }

    void render_office()
    {
        fill_rect(office_rail, {25, 37, 49, 255});
        for (const auto& tab : office_tabs) {
            const auto& box = tab.box;
            const bool selected = tab.shelf == office_->shelf;
            if (selected) fill_rect(box, {54, 71, 88, 255});
            text(box.x + (box.w - 8 * std::string_view(tab.title).size()) / 2, box.y + 10, tab.title,
                selected ? SDL_Color{249, 196, 129, 255} : SDL_Color{226, 232, 240, 255});
        }
        if (office_->collection) {
            const auto& title = office_->collections()[*office_->collection].title;
            text(collection_back.x + 5, collection_back.y + 8, "<  " + title, {166, 190, 211, 255});
        }
        for (int row = 0; row < visible_office_rows && scroll_ + row < office_->rows(); ++row) {
            const auto y = office_row_y + row * office_row_height;
            if (scroll_ + row == selection_) fill_rect({24, y, 236, office_row_height - 2}, {45, 60, 78, 255});
            text(32, y + 9, office_->label(scroll_ + row).substr(0, 28));
        }
        if (!office_->rows()) text(32, office_row_y + 9, "No items on this disc");

        const auto title = office_->detail.empty() ? std::string_view("Office") : std::string_view(office_->detail);
        text(office_preview.x, 64, title.substr(0, 54));
        if (office_->detail.empty()) {
            fill_rect(go_to_trial_button, {44, 56, 72, 255});
            text(go_to_trial_button.x + (trial_entered_ ? 3 : 7), go_to_trial_button.y + 9,
                trial_entered_ ? "Resume trial" : "Go to trial");
        }
        if (!office_->detail.empty()) {
            fill_rect(preview_back, {44, 56, 72, 255});
            text(preview_back.x + 15, preview_back.y + 9, "Back");
        } else if (office_->shelf == OfficeShelf::witnesses) {
            fill_rect(ask_questions, {44, 56, 72, 255});
            text(ask_questions.x + 10, ask_questions.y + 9, "Ask questions");
        }
        if (office_->document) {
            render_document();
        } else if (movie_) {
            render_video(office_preview);
        } else {
            render_fitted(artwork_.texture(office_->art), office_preview);
        }
    }

    void render_interviews()
    {
        fill_rect(office_rail, {25, 37, 49, 255});
        text(32, 69, interview_->topic ? "Questions" : (interview_->witness ? "Topics" : "Witnesses"));
        for (int row = 0; row < visible_interview_rows && scroll_ + row < interview_->rows(); ++row) {
            const auto y = interview_row_y + row * interview_row_height;
            if (scroll_ + row == selection_) fill_rect({24, y, 236, interview_row_height - 4}, {45, 60, 78, 255});
            auto label = interview_->label(scroll_ + row);
            for (int line = 0; line < 3 && !label.empty(); ++line) {
                constexpr std::size_t columns = 27;
                auto take = std::min(columns, label.size());
                if (take < label.size()) {
                    const auto space = label.rfind(' ', take);
                    if (space != std::string_view::npos && space != 0) take = space;
                }
                text(32, y + 9 + 14 * line, label.substr(0, take));
                label.remove_prefix(take);
                while (!label.empty() && label.front() == ' ') label.remove_prefix(1);
            }
        }

        auto title = std::string(interview_->location == mohawk::InterviewLocation::courtroom ? "Courtroom" : "Interviews");
        if (interview_->witness) {
            const auto& witness = interview_->witnesses[*interview_->witness];
            title = witness.name;
            if (interview_->topic) title += " / " + witness.topics[*interview_->topic].title;
        }
        const bool courtroom = interview_->location == mohawk::InterviewLocation::courtroom;
        text(office_preview.x, 64, std::string_view(title).substr(0, courtroom ? 37 : 54));
        if (courtroom) draw_case_button(close_arguments_button, "Close case", !interview_->turn);
        fill_rect(preview_back, {44, 56, 72, 255});
        text(preview_back.x + 15, preview_back.y + 9, "Back");
        if (movie_ || background_ || texture_) render_video(office_preview);
        else render_fitted(artwork_.texture(interview_->art ? interview_->art : office_->art), office_preview);
    }

    int bar_width(std::string_view label) const
    {
        return story_ ? story_->text_width(label) : int(label.size()) * 8;
    }

    void bar_text(float x, float y, std::string_view label, SDL_Color ink)
    {
        // The standalone browser can run before a game disc is open.
        if (story_) story_->print(x, y, label, ink);
        else text(x, y+3, label, ink);
    }

    void bar_status(std::string label, float right)
    {
        if (label.empty()) return;
        const float limit = wide_.width ? right-(wide_.side ? 875 : 399) :
            right-settings_button.x-settings_button.w-6;
        if (limit < bar_width("...")) return;
        if (bar_width(label) > limit) {
            while (!label.empty() && bar_width(label)+bar_width("...") > limit) label.pop_back();
            label += "...";
        }
        const float x = right - bar_width(label);
        bar_text(x, 13, label, bar_gold);
        if (wide_.width && x < 418) return;
        if (label == "Office" || label == "Documents") {
            // Small file folder on the same pixel grid as the disc text.
            fill_rect({x-27, 13, 8, 4}, bar_amber);
            fill_rect({x-27, 15, 19, 12}, bar_amber);
            fill_rect({x-25, 17, 15, 8}, bar_black);
            fill_rect({x-25, 19, 15, 1}, bar_amber);
        } else if (label == "Tapes") {
            fill_rect({x-28, 14, 20, 13}, bar_amber);
            fill_rect({x-26, 16, 16, 7}, bar_black);
            fill_rect({x-24, 18, 3, 3}, bar_gold);
            fill_rect({x-15, 18, 3, 3}, bar_gold);
        }
    }

    void render_menu_bar()
    {
        fill_rect({0,0,float(canvas_.x),menu_height},bar_black);
        const auto heading = [&](SDL_FRect tab, std::string_view title, bool active, bool hot) {
            const auto ink = active ? bar_gold : hot ? bar_white : bar_amber;
            fill_rect({tab.x+14, 6, 14, 28}, active ? bar_red : bar_blue);
            if (story_) {
                story_->menu_heading(tab.x+9, title, ink);
            } else {
                std::string spaced;
                for (unsigned char c : title) {
                    spaced += char(std::toupper(c));
                    spaced += ' ';
                }
                text(tab.x+17, 16, spaced, ink);
            }
            return ink;
        };
        for (int i = 0; i < int(menus.size()); ++i) {
            const auto tab = menu_area(i);
            const bool active = menu_ == i;
            const auto ink = heading(tab, menus[i].title, active, menu_ < 0 && hovered_tab_ == i);
            const float x = tab.x+tab.w-17, base = active ? 23.f : 18.f, tip = active ? 18.f : 23.f;
            const SDL_FColor tint{ink.r/255.f, ink.g/255.f, ink.b/255.f, 1};
            const SDL_Vertex arrow[]{{{x,base},tint,{}}, {{x+10,base},tint,{}}, {{x+5,tip},tint,{}}};
            check(SDL_RenderGeometry(renderer_.get(), nullptr, arrow, 3, nullptr, 0), "Could not draw the menu arrow");
        }
        // Settings opens directly, so it has no drop-down arrow.
        const bool hot = hovered_tab_ == int(menus.size());
        const auto tab = settings_tab();
        if (story_layout_ && canvas_.x!=640) {
            story_->symbol(story::Symbol::degree,{11,7,26,26});
            fill_rect({45,8,1,23},bar_rule);
            fill_rect({0,39,float(canvas_.x),1},{166,112,47,255});
            fill_rect({tab.x-3,9,1,22},bar_rule);
            story_->symbol(story::Symbol::gear,{tab.x+9,10,19,19});
            story_->menu_heading(tab.x+34,"Settings",hot ? bar_white : bar_amber);
            bar_text(tab.x+175,13,"F10",bar_gold);
        } else heading(tab,"Settings",false,hot);
        if (!story_layout_ && !media_.empty())
            bar_status(media_.size() == 2 ? "Discs 1 & 2" : media_.front()->image.volume_label(), 781);
    }

    void render_dropdown()
    {
        const auto box = dropdown(menu_);
        fill_rect(box, {157,82,23,255});
        fill_rect({box.x+1, box.y, box.w-2, box.h-1}, bar_black);
        fill_rect({box.x, box.y, box.w, 2}, bar_amber);
        const auto items = menus[menu_].items;
        for (int i = 0; i < int(items.size()); ++i) {
            const auto& item = items[i];
            const float y = box.y + menu_padding + i*menu_row_height;
            const bool hot = menu_row_ == i;
            if (item.action == Action::save_case || item.action == Action::quit || item.action == Action::achievements)
                fill_rect({box.x+12, y-1, box.w-24, 1}, bar_rule);
            if (hot) {
                fill_rect({box.x+2, y, box.w-4, menu_row_height-1}, bar_hover);
                if (story_) story_->draw(102, box.x+7, y+3);
                else text(box.x+9, y+9, ">", bar_red);
            }
            bar_text(box.x+24, y+6, item.title, hot ? bar_white : bar_gold);
            const float right = box.x + box.w - 13;
            const auto ink = hot ? bar_gold : bar_amber;
            if (story_) story_->menu_shortcut(right, y+6, item.shortcut, ink);
            else bar_text(right-bar_width(item.shortcut), y+6, item.shortcut, ink);
        }
    }

    void render()
    {
        story_layout_ = story_visible();
        SDL_Point target{800,520};
        if (story_layout_) {
            int w, h;
            check(SDL_GetRenderOutputSize(renderer_.get(),&w,&h),"Could not measure the playback window");
            target = story::canvas_size(settings_.layout,w,h);
        }
        if (canvas_.x!=target.x || canvas_.y!=target.y) {
            check(SDL_SetRenderLogicalPresentation(renderer_.get(),target.x,target.y,
                SDL_LOGICAL_PRESENTATION_LETTERBOX), "Could not resize case canvas");
            canvas_ = target;
            if (story_) story_->mouse = {-1,-1};
            if (office_) office_->scroll_press.reset();
            if (achievement_panel_) achievement_panel_->resize(canvas_.x);
            hovered_tab_ = -1;
        }
        wide_ = {};
        color(story_layout_ ? bar_black : SDL_Color{15,20,27,255});
        check(SDL_RenderClear(renderer_.get()), "Could not clear the playback canvas");
        render_menu_bar();

        if (!story_layout_) fill_rect(stage, {5, 8, 12, 255});
        if (story_layout_) {
            render_story();
        } else if (showing_trial_opening()) {
            const auto& cue = scene_sequence_->cues[scene_sequence_->current];
            text(27, 66, cue.disc == 1 ? "Trial introduction" : "Opening statement");
            fill_rect(preview_back, {44, 56, 72, 255});
            text(preview_back.x + 15, preview_back.y + 9, "Skip");
            render_video(trial_stage);
        } else if (showing_verdict()) {
            text(27, 66, "Verdict");
            draw_case_button(preview_back, "Skip");
            render_video(trial_stage);
        } else if (closing_) {
            render_case_review();
        } else if (on_verdict_screen()) {
            render_trial_result();
        } else if (interview_) {
            render_interviews();
        } else if (office_open_) {
            render_office();
        } else if (browsing_) {
            text(stage.x + 14, stage.y + 7, browsing_tapes_ ? "Tapes" : "QuickTime movies", {166, 190, 211, 255});
            for (int row = 0; row < visible_movies && scroll_ + row < static_cast<int>(catalog().size()); ++row) {
                const auto y = stage.y + 20 + row * row_height;
                if (scroll_ + row == selection_) fill_rect({stage.x + 5, y, stage.w - 10, row_height}, {45, 60, 78, 255});
                text(stage.x + 14, y + 8, catalog()[scroll_ + row]);
            }
        } else if (movie_ || background_ || !scene_layers_.empty()) {
            render_video(stage);
        } else {
            text(stage.x + 22, stage.y + 28, "Choose File > Open discs or press Ctrl+O to set up your game.");
            text(stage.x + 22, stage.y + 52, "Select CUE sheets or ISO images, together or one disc at a time.");
            text(stage.x + 22, stage.y + 76, "Your disc locations will be remembered.");
        }

        if (!story_layout_) {
            if (!movie_path_.empty()) text(16, 486, movie_path_);
            if (!status_.empty()) text(16, 503, status_, {174, 196, 213, 255});
            else if (office_open_ && office_->document && document_view_height() < office_->document->h) {
                text(16, 503, "Scroll or use Page Up and Page Down to read the document", {174, 196, 213, 255});
            }
            if (movie_ || scene_sequence_ || playing_question_prompt()) text(712, 486, playing_ ? "Playing" : "Paused", {240, 183, 106, 255});
        }

        notice_area_ = {};
        if (!filter_notice_.empty() && menu_ < 0) {
            // Start the timer after the first frame's artwork has been processed.
            const auto now = SDL_GetTicks();
            if (!filter_notice_until_) filter_notice_until_ = now + 1600;
            if (now >= filter_notice_until_) filter_notice_.clear();
            else {
                const float width = float(bar_width(filter_notice_)) + 22;
                fill_rect({8,48,width,30},bar_black);
                fill_rect({8,48,3,30},bar_amber);
                bar_text(20,55,filter_notice_,bar_gold);
            }
        }
        if (menu_ >= 0) render_dropdown();
        else if (achievement_panel_) achievement_panel_->draw();
        else if (story_layout_ && !story_playing() && !story_->confirm && !achievement_notice_.empty() &&
                 SDL_GetTicks() < notice_until_) {
            notice_area_ = cue::draw_achievement_notice(renderer_.get(),*story_,achievement_notice_,
                                                        (wide_.width ? wide_.picture.x+wide_.picture.w : 640.f)-8);
        }
    }

    Window window_{nullptr, SDL_DestroyWindow};
    Renderer renderer_{nullptr, SDL_DestroyRenderer};
    fs::path settings_file_;
    cue::ViewSettings settings_;
    std::string filter_notice_;
    Uint64 filter_notice_until_ = 0;
    cue::AchievementLog achievements_;
    story::Achievements achievement_notice_;
    SDL_FRect notice_area_{};
    Uint64 notice_until_ = 0;
    struct PanelPause { Uint64 opened; bool playing, music_only; };
    std::optional<PanelPause> panel_pause_;
    cue::DisplayMode last_fullscreen_ = cue::DisplayMode::borderless;
    std::vector<cue::GraphicsDevice> devices_;
    std::string active_gpu_;
    bool gpu_warning_ = false;
    fs::path disc_file_;
    cue::DiscPaths disc_paths_;
    cue::VideoFilter video_filter_;
    cue::SceneComposite composite_;
    bool movie_over_scene_ = false;
    cue::ArtRenderer artwork_{renderer_.get(), video_filter_};
    cue::VideoFrame original_frame_, prepared_frame_;
    Texture texture_{nullptr, SDL_DestroyTexture};
    cue::Artwork background_;
    std::vector<SceneLayer> scene_layers_;
    Audio audio_{nullptr, SDL_DestroyAudioStream};
    std::optional<cue::MidiTrack> synthesizer_;
    std::vector<std::byte> fade_midi_;
    std::optional<SceneMusic> music_;
    DiscSet media_;
    std::unique_ptr<cue::Movie> movie_;
    std::shared_ptr<Selection> pending_;
    std::deque<cue::VideoFrame> frames_;
    std::vector<float> samples_;
    std::vector<std::string> movies_;
    std::vector<std::string> tape_names_;
    std::optional<OfficeDesk> office_;
    std::optional<InterviewDesk> interview_;
    std::optional<SceneSequence> scene_sequence_;
    std::optional<courtroom::Score> closing_;
    std::optional<TrialResult> verdict_;
    std::string movie_path_;
    cue::MovieKind movie_kind_ = cue::MovieKind::standard;
    std::string status_;
    std::optional<Scene> scene_override_;
    std::optional<mohawk::MovieAsset> movie_composition_;
    fs::path case_file_; // Explicit --case-file bypasses the interactive dialogs.
    fs::path last_case_;
    std::string soundfont_;
    checkpoint::History history_;
    SDL_Point scene_layer_size_{positioned_scene_width, positioned_scene_height};
    SDL_Rect aperture_{};
    std::uint64_t clock_ = 0;
    std::uint64_t movie_audio_bytes_ = 0;
    double video_delay_ = 0;
    double paused_at_ = 0;
    double shown_time_ = 0;
    int menu_ = -1, menu_row_ = -1, hovered_tab_ = -1;
    int selection_ = 0;
    int scroll_ = 0;
    bool running_ = true;
    bool browsing_ = false;
    bool browsing_tapes_ = false;
    bool office_open_ = false;
    bool trial_entered_ = false;
    bool playing_ = false;
    bool end_ = false;
    bool raw_ = false;
    bool snapshot_mode_ = false;
    bool title_ = false, story_layout_ = false;
    SDL_Point canvas_{800,520};
    story::WideLayout wide_{};
    Uint64 title_deadline_ = 0;
    SDL_Point story_origin_{0, 4};
    std::optional<story::Screen> story_;
    std::optional<cue::AchievementPanel> achievement_panel_;
    ReelMode reel_mode_ = ReelMode::idle;
    cue::Artwork story_art_;
    std::vector<SceneLayer> story_layers_;
    std::deque<std::string> tapes_left_;
};

} // namespace

#ifdef IN1D_STORY_TEST
#include "test_story_player.hpp"
#else
static std::optional<int> configure_graphics(Launch& launch, const fs::path& file, int argc, char** argv)
{
    const auto* driver = SDL_getenv("SDL_VIDEO_DRIVER");
    const bool interactive = launch.snapshot.empty() && !launch.hidden &&
        (!driver || (std::string_view(driver) != "dummy" && std::string_view(driver) != "offscreen"));
    if (!interactive && (launch.gpu.empty() || launch.gpu == "ask")) {
        launch.gpu = "auto";
        return {};
    }

    launch.devices = cue::graphics_devices();
    const auto saved = cue::ViewSettings::load(file);
    const bool ask = launch.gpu == "ask";
    const bool explicit_gpu = !ask && !launch.gpu.empty();
    if (!explicit_gpu) launch.gpu = saved.gpu;
    auto choice = cue::choose_gpu(launch.devices, launch.gpu);
    const bool picker = interactive && !explicit_gpu && (ask || choice.prompt);
    if (picker) {
        const Sdl setup(false);
        cue::SettingsDraft draft{saved};
        if (launch.video) draft.values.video = *launch.video;
        // Setup must also work before the user has ever selected a disc.
        std::optional<disc::Image> theme;
        const auto first = launch.disc.empty() ? cue::DiscPaths::load(user_file("discs.ini")).first : launch.disc;
        for (const auto& path : {first, launch.additional_disc}) {
            if (path.empty()) continue;
            try {
                theme.emplace(path);
                if (theme->volume_label() == "1STDEGREE1") break;
                theme.reset();
            } catch (const std::exception&) {
                // The normal disc picker will handle offline/missing images.
            }
        }
        if (cue::settings_window(nullptr, launch.devices, draft, {}, nullptr, theme ? &*theme : nullptr)
            != cue::DialogResult::apply) return 0;
        launch.gpu = draft.values.gpu;
        if (!draft.remember) draft.values.gpu.clear();
        if (!draft.video_selected) draft.values.video = saved.video;
        else launch.video = draft.values.video;
        if (!draft.values.save(file))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Settings",
                "Could not save your settings. This choice will apply for this session.", nullptr);
        choice = cue::choose_gpu(launch.devices, launch.gpu);
    }
    if (choice.missing) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "GPU %s unavailable. Using the system default.", launch.gpu.c_str());
    }
    if (!choice.index) {
        launch.gpu = "auto";
        return {};
    }
    try {
        return cue::start_on_gpu(launch.devices[choice.index-1], picker, argc, argv,
                                 launch.video ? cue::video_mode_name(*launch.video) : nullptr);
    } catch (const std::exception& error) {
        launch.gpu = "auto";
        const std::string message = std::string("Using the system default. ") + error.what();
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "%s", message.c_str());
        if (interactive) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Graphics processor", message.c_str(), nullptr);
        return {};
    }
}

int main(int argc, char** argv)
{
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--help") {
            usage(std::cout);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--version") {
            std::cout << "In the 1st Degree Enhanced " << IN1D_VERSION << '\n';
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--list-gpus") {
            std::cout << "auto\tSystem default\n";
            for (const auto& device : cue::graphics_devices())
                std::cout << device.id << '\t' << device.name << '\n';
            return 0;
        }
        auto launch = arguments(argc, argv);
        const auto file = user_file("view.ini");
        if (auto result = configure_graphics(launch, file, argc, argv)) return *result;
        const Sdl sdl(launch.snapshot.empty());
        Player player(launch, file, launch.snapshot.empty() ? user_file("discs.ini") : fs::path{});
        if (!launch.disc.empty()) {
            const std::array paths{launch.disc, launch.additional_disc};
            player.open_discs(std::span{paths}.first(launch.additional_disc.empty() ? 1 : 2),
                launch.movie.empty() && !launch.resume && !launch.asset ? OpenMode::play : OpenMode::preview);
        } else if (!launch.resume) {
            player.open_saved_discs();
        }
        if (launch.resume) player.resume_case();
        if (launch.asset) player.preview_asset(*launch.asset, !launch.snapshot.empty());
        if (!launch.movie.empty()) player.open_movie(launch.movie, !launch.snapshot.empty());
        if (launch.snapshot.empty()) player.run();
        else player.snapshot(launch.time, launch.snapshot);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "cue-play: " << error.what() << '\n';
        return 1;
    }
}
#endif
