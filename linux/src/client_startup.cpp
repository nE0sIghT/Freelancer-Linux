#include "linux_port/client_startup.h"
#include "linux_port/path_util.h"
#include "linux_port/xdg_config.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace fl_port {
bool prepare_client_data_override(const char* path,std::string& error) {
    if (!path || !*path) { error="DATA override is empty";return false; }
    std::error_code status;
    const auto absolute=std::filesystem::absolute(path,status);
    if (status) { error="cannot resolve DATA override: "+status.message();return false; }
    if (setenv("FREELANCER_DATA",absolute.c_str(),1)!=0) {
        error="cannot store DATA override";return false;
    }
    return true;
}
namespace {
bool probe_directory(const std::string& requested,std::string& resolved,std::string& error) {
    if (requested.empty()) {
        error="DATA path is empty or exceeds the legacy configuration capacity";return false;
    }
    std::error_code status;
    const auto cwd=std::filesystem::current_path(status);
    if (status) { error="cannot read runtime working directory: "+status.message();return false; }
    const auto root=resolve_path_case_insensitive(cwd,requested);
    if (!root || !std::filesystem::is_directory(*root,status)) {
        error="DATA directory not found: "+requested;return false;
    }
    const auto canonical=std::filesystem::canonical(*root,status);
    if (status) { error="cannot resolve DATA directory: "+status.message();return false; }
    const auto path=canonical.string();
    // DisplaySettings stores a fixed 0x104-byte path. Never silently truncate
    // a native override into a different directory or change shared layouts.
    if (path.size()>=0x104) {
        error="DATA path exceeds the current 259-byte engine limit";return false;
    }
    const auto marker=resolve_path_case_insensitive(canonical,
        "CHARACTERS/ANIMATIONS/FACIALMALE.ANM");
    if (!marker || !std::filesystem::is_regular_file(*marker,status)) {
        error="DATA startup marker is missing: "+path+"/CHARACTERS/ANIMATIONS/FACIALMALE.ANM";
        return false;
    }
    resolved=path;
    return true;
}

bool default_ini_path(const std::string& path) {
    auto normalized = normalize_path_separators(path);
    for (auto& ch : normalized) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return normalized == "../data" || normalized == "../data/";
}

constexpr int kLanguageWindowWidth = 360;
constexpr int kLanguageTitleHeight = 34;
constexpr SDL_FRect kLanguageMinimize{296, 0, 32, kLanguageTitleHeight};
constexpr SDL_FRect kLanguageClose{328, 0, 32, kLanguageTitleHeight};

SDL_HitTestResult SDLCALL language_dialog_hit_test(SDL_Window*, const SDL_Point* point, void*) {
    if (point->y < kLanguageTitleHeight && point->x < kLanguageMinimize.x)
        return SDL_HITTEST_DRAGGABLE;
    return SDL_HITTEST_NORMAL;
}

DataLanguageResult choose_language(std::string& language, std::string& error) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        error = SDL_GetError();
        return DataLanguageResult::Error;
    }
    // The Wayland compositor may leave decorations to the application.
    // Give this launcher window controls even without the host's libdecor plugin.
    const bool drawTitle = std::string_view(SDL_GetCurrentVideoDriver()) == "wayland";
    const int titleHeight = drawTitle ? kLanguageTitleHeight : 0;
    SDL_Window* window = SDL_CreateWindow("Freelancer - Game language",
        kLanguageWindowWidth, 132 + titleHeight, drawTitle ? SDL_WINDOW_BORDERLESS : 0);
    if (window && drawTitle)
        SDL_SetWindowHitTest(window, language_dialog_hit_test, nullptr);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, "software") : nullptr;
    auto result = DataLanguageResult::Error;
    if (renderer) {
        const float bodyTop = static_cast<float>(titleHeight);
        const SDL_FRect buttons[] = {{20, bodyTop + 66, 152, 44}, {188, bodyTop + 66, 152, 44}};
        const char* labels[] = {"English", "Russian"};
        int selected = 0;
        for (;;) {
            SDL_SetRenderDrawColor(renderer, 20, 26, 35, 255);
            SDL_RenderClear(renderer);
            if (drawTitle) {
                const SDL_FRect title{0, 0, kLanguageWindowWidth, kLanguageTitleHeight};
                SDL_SetRenderDrawColor(renderer, 37, 47, 62, 255);
                SDL_RenderFillRect(renderer, &title);
                SDL_SetRenderDrawColor(renderer, 234, 240, 249, 255);
                SDL_RenderDebugText(renderer, 12, 13, "Freelancer");
                SDL_RenderDebugText(renderer, kLanguageMinimize.x + 12, 12, "-");
                SDL_RenderDebugText(renderer, kLanguageClose.x + 12, 12, "X");
            }
            for (int i = 0; i < 2; ++i) {
                SDL_SetRenderDrawColor(renderer, 38, i == selected ? 98 : 49, 120, 255);
                SDL_RenderFillRect(renderer, &buttons[i]);
            }
            SDL_SetRenderScale(renderer, 2, 2);
            SDL_SetRenderDrawColor(renderer, 234, 240, 249, 255);
            SDL_RenderDebugText(renderer, 10, 14 + bodyTop / 2, "Choose game language");
            for (int i = 0; i < 2; ++i)
                SDL_RenderDebugText(renderer, (buttons[i].x + 20) / 2, 40 + bodyTop / 2, labels[i]);
            SDL_SetRenderScale(renderer, 1, 1);
            if (!SDL_RenderPresent(renderer)) break;

            SDL_Event event;
            if (!SDL_WaitEvent(&event)) break;
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
                result = DataLanguageResult::Cancelled;
                break;
            }
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                const SDL_FPoint click{event.button.x, event.button.y};
                if (drawTitle && SDL_PointInRectFloat(&click, &kLanguageClose)) {
                    result = DataLanguageResult::Cancelled;
                    break;
                }
                if (drawTitle && SDL_PointInRectFloat(&click, &kLanguageMinimize)) {
                    SDL_MinimizeWindow(window);
                    continue;
                }
                for (int i = 0; i < 2; ++i) {
                    if (SDL_PointInRectFloat(&click, &buttons[i])) {
                        selected = i;
                        result = DataLanguageResult::Ready;
                    }
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                switch (event.key.key) {
                case SDLK_LEFT: selected = 0; break;
                case SDLK_RIGHT: selected = 1; break;
                case SDLK_TAB: selected = 1 - selected; break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER: result = DataLanguageResult::Ready; break;
                default: break;
                }
            }
            if (result == DataLanguageResult::Ready) {
                language = selected == 0 ? "en" : "ru";
                break;
            }
        }
    }
    if (result == DataLanguageResult::Error) error = SDL_GetError();
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return result;
}
}

bool probe_client_data(const char* configured,std::string& resolved,std::string& error) {
    resolved.clear();
    error.clear();
    if (const auto* override = std::getenv("FREELANCER_DATA"))
        return probe_directory(override, resolved, error);
    const std::string ini = configured ? configured : "";
    if (!default_ini_path(ini)) return probe_directory(ini, resolved, error);

    std::filesystem::path user = XdgConfig().base_dir(XdgDir::Data);
    if (!user.is_absolute()) {
        const auto* home = std::getenv("HOME");
        user = home ? std::filesystem::path(home) / ".local/share" : std::filesystem::path();
    }
    if (user.is_absolute() &&
        probe_directory((user / "freelancer/game/DATA").string(), resolved, error))
        return true;

#ifdef FL_SYSTEM_GAME_DATA_ROOT
    if (probe_directory((std::filesystem::path(FL_SYSTEM_GAME_DATA_ROOT) / "DATA").string(),
                        resolved, error))
        return true;
#endif

    const auto* system = std::getenv("XDG_DATA_DIRS");
    std::string dirs = system && *system ? system : "/usr/local/share:/usr/share";
    for (std::size_t start = 0; start < dirs.size();) {
        const auto end = dirs.find(':', start);
        std::filesystem::path base = dirs.substr(start, end - start);
        if (base.is_absolute() &&
            probe_directory((base / "freelancer/game/DATA").string(), resolved, error))
            return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return probe_directory(ini, resolved, error);
}

DataLanguageResult select_client_data_language(std::string& resolved, bool interactive,
                                               std::string& error) {
    const auto installation = std::filesystem::path(resolved).parent_path();
    const bool alreadyRussian = installation.filename() == "ru" &&
        installation.parent_path().filename() == "languages";
    const auto base = alreadyRussian
        ? installation.parent_path().parent_path() : installation;
    const auto russian = base / "languages/ru/DATA";
    std::string language;
    if (const auto* requested = std::getenv("FREELANCER_LANGUAGE")) {
        language = requested;
        if (language != "en" && language != "ru") {
            error = "language must be en or ru";
            return DataLanguageResult::Error;
        }
    } else if (!alreadyRussian && interactive &&
               (std::getenv("WAYLAND_DISPLAY") || std::getenv("DISPLAY")) &&
               std::filesystem::is_directory(russian)) {
        const auto result = choose_language(language, error);
        if (result == DataLanguageResult::Error) {
            error = "cannot open the language selector: " + error +
                ". Use --language en or --language ru";
            return DataLanguageResult::Error;
        }
        if (result == DataLanguageResult::Cancelled) return result;
    }
    if (language.empty() || (language == "en" && !alreadyRussian))
        return DataLanguageResult::Ready;
    if (probe_directory((language == "ru" ? russian : base / "DATA").string(), resolved, error))
        return DataLanguageResult::Ready;
    if (language == "ru") error = "Russian game data is unavailable: " + error;
    return DataLanguageResult::Error;
}
}
