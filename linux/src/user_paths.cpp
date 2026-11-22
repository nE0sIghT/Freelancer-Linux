#include "linux_port/user_paths.h"
#include "linux_port/xdg_config.h"
#include "linux_port/path_util.h"
#include <cstring>
#include <filesystem>

namespace fl_port
{
    namespace
    {
        bool Directory(char* output, std::size_t capacity, XdgDir kind, const char* child)
        {
            if (!output || !capacity) return false;
            output[0] = 0;
            XdgConfig config;
            std::filesystem::path path(config.app_dir(kind));
            if (child) path /= child;
            const std::string text = path.string();
            if (text.size() >= capacity) return false;
            std::error_code error;
            std::filesystem::create_directories(path, error);
            if (error) return false;
            clear_path_resolve_cache();
            std::memcpy(output, text.c_str(), text.size() + 1);
            return true;
        }
    }

    bool user_data_path(char* output, std::size_t capacity)
    {
        return Directory(output, capacity, XdgDir::State, nullptr);
    }

    bool user_local_data_path(char* output, std::size_t capacity)
    {
        return Directory(output, capacity, XdgDir::Data, nullptr);
    }

    bool screenshot_path(char* output, std::size_t capacity)
    {
        return Directory(output, capacity, XdgDir::Data, "screenshots");
    }
}
