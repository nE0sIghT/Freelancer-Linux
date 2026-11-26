#include "linux_port/windows.h"
#include <fontconfig/fontconfig.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

int main(int argc, char** argv)
{
    if (argc != 2) return 1;
    FcConfig* config = FcInitLoadConfigAndFonts();
    FcPattern* pattern = FcNameParse(reinterpret_cast<const FcChar8*>("sans-serif"));
    if (!config || !pattern || !FcConfigSubstitute(config, pattern, FcMatchPattern)) return 2;
    FcDefaultSubstitute(pattern);
    FcResult result;
    FcPattern* match = FcFontMatch(config, pattern, &result);
    FcChar8* file = nullptr;
    if (!match || FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch) return 3;
    const std::string fontFile(reinterpret_cast<char*>(file));
    FcPatternDestroy(match);
    FcPatternDestroy(pattern);
    FcConfigDestroy(config);

    char path[] = "/tmp/freelancer-font-fixture-XXXXXX";
    if (!mkdtemp(path)) return 4;
    const std::filesystem::path root(path);
    std::filesystem::create_directories(root / "data/FONTS");
    std::filesystem::copy_file(fontFile, root / "data/FONTS/fixture.ttf");
    const auto fontConfig = root / "fonts.conf";
    { std::ofstream out(fontConfig); out << "<?xml version=\"1.0\"?><fontconfig></fontconfig>"; }
    if (setenv("FONTCONFIG_FILE", fontConfig.c_str(), 1)) return 5;
    const std::filesystem::path data = root / (std::string(argv[1]) == "present" ? "data" : "missing");
    if (setenv("FREELANCER_DATA", data.c_str(), 1)) return 6;
    LOGFONTA description{};
    description.lfHeight = -24;
    HFONT font = CreateFontIndirectA(&description);
    const bool expected = std::string(argv[1]) == "present";
    const bool ok = (font != nullptr) == expected;
    if (font) DeleteObject(font);
    std::filesystem::remove_all(root);
    return ok ? 0 : 7;
}
