#if defined(_WIN32)
#include "./win32_utils.hpp"
#include <windows.h>
#include <codecvt>
#include <locale>

namespace onora::win32_utils {
    std::string get_err(std::uint32_t errcode) {
        char* msg_buf;
        std::uint32_t chars = FormatMessageA(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,
            errcode,
            0,
            reinterpret_cast<char*>(&msg_buf),
            0,
            nullptr
        );
        if(chars == 0) throw std::runtime_error(std::format("get_wstr: error: {}", GetLastError()));
        std::string s(msg_buf);
        LocalFree(msg_buf);
        return s;
    }
}
#endif