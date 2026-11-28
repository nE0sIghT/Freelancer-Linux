#pragma once

#include <cstdlib>

namespace ui_improvements
{
enum Feature
{
    WaypointLabels,
    BaseInfoLayout,
    MissionSolarCards,
    ReputationRequirements,
    ClipboardShortcuts,
    FullPilotNames,
    ExcludeGroupTargets,
    FactionlessCaption,
    VolumePreviews,
    BarrelMuzzleFlashes,
    CursorColors,
    MultibarrelSounds,
    PlayerLights,
    WeaponAnimations,
    Count
};

struct Option
{
    const char* key;
    const char* environment;
    const char* label;
};

inline constexpr Option options[Count] = {
    {"waypoint_labels", "FREELANCER_WAYPOINT_LABELS", "Waypoint names and numbers"},
    {"base_info_layout", "FREELANCER_BASE_INFO_LAYOUT", "Align entries in base information"},
    {"mission_solar_cards", "FREELANCER_MISSION_SOLAR_CARDS", "Information for mission objects"},
    {"reputation_requirements", "FREELANCER_REPUTATION_REQUIREMENTS", "Show required reputation as a percentage"},
    {"clipboard_shortcuts", "FREELANCER_CLIPBOARD_SHORTCUTS", "Copy and paste shortcuts"},
    {"full_pilot_names", "FREELANCER_FULL_PILOT_NAMES", "Full pilot names"},
    {"exclude_group_targets", "FREELANCER_EXCLUDE_GROUP_TARGETS", "Skip group members when targeting the closest enemy"},
    {"factionless_caption", "FREELANCER_FACTIONLESS_CAPTION", "Show “None” for ships without a faction"},
    {"volume_previews", "FREELANCER_VOLUME_PREVIEWS", "Improved music and ambience previews"},
    {"barrel_muzzle_flashes", "FREELANCER_BARREL_MUZZLE_FLASHES", "Muzzle flash on every barrel"},
    {"cursor_colors", "FREELANCER_CURSOR_COLORS", "Group and trade-request cursor colors"},
    {"multibarrel_sounds", "FREELANCER_MULTIBARREL_SOUNDS", "Fix multi-barrel firing sounds"},
    {"player_lights", "FREELANCER_PLAYER_LIGHTS", "Enable light sources on the player ship"},
    {"weapon_animations", "FREELANCER_WEAPON_ANIMATIONS", "Enable mounted weapon animations"},
};

inline bool is_on(const char* value)
{
    return value && value[0] == '1' && value[1] == '\0';
}

template <Feature feature>
inline bool enabled()
{
    static const bool active = is_on(std::getenv(options[feature].environment));
    return active;
}
}
