#include "path.hpp"
#if defined(_WIN32)
#include "win32_utils.hpp"
#include <libloaderapi.h>
#else
#include <unistd.h>
#endif

namespace onora::path {
    auto executablePath() -> std::filesystem::path {
    #if defined(__APPLE__)
        std::array<char, 4096> buf{};
        uint32_t size = static_cast<uint32_t>(buf.size());
        if (_NSGetExecutablePath(buf.data(), &size) != 0) {
            return {};
        }
        return std::filesystem::path(buf.data());
    #elif defined(_WIN32)
        auto path = onora::win32_utils::get_wstr<std::filesystem::path>(
            [](wchar_t* buf, std::uint32_t size){ return GetModuleFileNameW(nullptr, buf, size); },
            [](std::wstring_view b){ return std::filesystem::path(b); }
        );
        return path;
    #else
        std::array<char, 4096> buf{};
        const ssize_t len = ::readlink("/proc/self/exe", buf.data(), buf.size() - 1);
        if (len <= 0) {
            return {};
        }
        buf[static_cast<size_t>(len)] = '\0';
        return { buf.data() };
    #endif
    }
}
