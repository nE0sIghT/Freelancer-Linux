// Display-mode list helpers for the native launcher.
//
// The pure functions below have no SDL or GTK dependencies: they merge,
// deduplicate and format resolution choices so the launcher and its tests can
// exercise identical logic. The only SDL use is reading fullscreen mode
// geometry from already-enumerated modes.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

namespace display_modes {

struct Mode {
    int width = 0;
    int height = 0;
};

inline std::string format(const Mode& mode) {
    return std::to_string(mode.width) + "x" + std::to_string(mode.height);
}

// Accepts the combo box id format "WIDTHxHEIGHT"; any other text (including
// "current", signs, trailing junk) is rejected.
inline bool parse(const std::string& text, Mode& out) {
    const std::size_t separator = text.find('x');
    if (separator == std::string::npos || separator == 0 ||
        separator + 1 >= text.size())
        return false;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (i != separator && (text[i] < '0' || text[i] > '9'))
            return false;
    char* end = nullptr;
    const long width = std::strtol(text.c_str(), &end, 10);
    if (end != text.c_str() + separator)
        return false;
    const long height = std::strtol(text.c_str() + separator + 1, &end, 10);
    if (*end != '\0' || width < 320 || height < 200 || width > 16384 || height > 16384)
        return false;
    out.width = static_cast<int>(width);
    out.height = static_cast<int>(height);
    return true;
}

// Removes width/height duplicates (the same geometry can appear at several
// refresh rates or formats) and sorts descending by pixel count, then width.
inline std::vector<Mode> dedup(const std::vector<Mode>& modes) {
    std::vector<Mode> unique;
    std::set<std::pair<int, int>> seen;
    for (const Mode& mode : modes) {
        if (mode.width <= 0 || mode.height <= 0)
            continue;
        if (seen.insert({mode.width, mode.height}).second)
            unique.push_back(mode);
    }
    std::sort(unique.begin(), unique.end(), [](const Mode& a, const Mode& b) {
        const long long areaA = static_cast<long long>(a.width) * a.height;
        const long long areaB = static_cast<long long>(b.width) * b.height;
        if (areaA != areaB)
            return areaA > areaB;
        return a.width > b.width;
    });
    return unique;
}

// Practical windowed sizes shown when fullscreen enumeration yields nothing
// usable (no display server, headless driver, or a display without modes).
inline std::vector<Mode> defaultWindowedModes() {
    static const Mode sizes[] = {
        {800, 600}, {1024, 600}, {1024, 768}, {1280, 720}, {1280, 960},
        {1280, 1024}, {1366, 768}, {1600, 900}, {1680, 1050}, {1920, 1080},
        {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}, {5120, 1440},
    };
    return {sizes, sizes + 15};
}

// Full list for the combo box: fullscreen and practical windowed geometries
// merged, deduplicated and sorted descending; the saved custom resolution is
// appended when the list would otherwise lose it (so the saved selection
// remains selectable).
inline std::vector<Mode> mergeLists(const std::vector<Mode>& fullscreen,
                                    const std::vector<Mode>& windowed,
                                    const std::string& saved) {
    std::vector<Mode> combined = fullscreen;
    combined.insert(combined.end(), windowed.begin(), windowed.end());
    std::vector<Mode> result = dedup(combined);
    Mode custom;
    if (parse(saved, custom)) {
        const bool present = std::any_of(result.begin(), result.end(),
                                         [&](const Mode& entry) {
                                             return entry.width == custom.width &&
                                                    entry.height == custom.height;
                                         });
        if (!present)
            result.push_back(custom);
    }
    return result;
}

} // namespace display_modes
