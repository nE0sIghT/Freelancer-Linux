#pragma once

#include <cstddef>

namespace fl_port
{
    bool user_data_path(char* output, std::size_t capacity);
    bool user_local_data_path(char* output, std::size_t capacity);
    bool screenshot_path(char* output, std::size_t capacity);
}
