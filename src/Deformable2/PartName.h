#pragma once

#include <string>
#include <string_view>

inline std::string DeformPartStem(std::string_view Path)
{
    const auto Separator = Path.find_last_of("/\\");
    if (Separator != std::string_view::npos)
        Path.remove_prefix(Separator + 1);
    // Archive names use the portion of the leaf before the first dot.
    return std::string(Path.substr(0, Path.find('.')));
}
