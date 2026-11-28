#pragma once

#include <cstdlib>
#include <cstring>

namespace render_distance_options
{
enum Setting
{
    SmallObjects,
    Effects,
    SettingCount
};

struct Option
{
    const char* key;
    const char* environment;
    const char* label;
};

inline constexpr Option options[SettingCount] = {
    {"small_object_distance", "FREELANCER_SMALL_OBJECT_DISTANCE", "Small object draw distance"},
    {"effect_distance", "FREELANCER_EFFECT_DISTANCE", "Particle and beam detail distance"},
};

struct Choice
{
    const char* id;
    const char* label;
    float scale;
};

inline constexpr Choice choices[] = {
    {"100", "Game default", 1.0f},
    {"125", "125%", 1.25f},
    {"150", "150%", 1.5f},
    {"200", "200%", 2.0f},
};

inline const Choice& choice(const char* id)
{
    if (id != nullptr)
        for (const Choice& candidate : choices)
            if (std::strcmp(id, candidate.id) == 0)
                return candidate;
    return choices[0];
}

template <Setting setting>
inline float scale()
{
    static const float value = choice(std::getenv(options[setting].environment)).scale;
    return value;
}
}
