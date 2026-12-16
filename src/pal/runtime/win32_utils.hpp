#if !defined(_WIN32)
#error "included win32_utils.hpp in non-windows file"
#endif

#include <concepts>
#include <span>
#include <windows.h>
#include <format>
#include <array>

namespace onora::win32_utils {
    std::string get_err(std::uint32_t errcode);

    template<typename T, typename F1, typename F2>
        // requires std::invocable<F1&, wchar_t*, std::uint32_t> &&
            // std::convertible_to<std::invoke_result_t<F1&, wchar_t*, std::uint32_t>, std::uint32_t> &&
            // std::invocable<F2&, std::span<wchar_t>> &&
            // std::convertible_to<std::invoke_result_t<F2&, std::span<wchar_t>>, T>
    T get_wstr(F1 get, F2 convert) {
        std::array<wchar_t, 4096> chars{};
        std::uint32_t res = get(chars.data(), chars.size());
        if(GetLastError() == ERROR_INSUFFICIENT_BUFFER) throw std::runtime_error("get_wstr: >4096 bytes");
        std::uint32_t e;
        if(res == 0 && (e = GetLastError())) throw std::runtime_error(std::format("get_wstr: error: {}", get_err(e)));
        return convert(std::wstring_view(chars.data(), res));
    }
}