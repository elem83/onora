#include "game_module_imp.hpp"

#include <format>
#include <print>

#if defined(_WIN32)
#include "win32_utils.hpp"
#include <process.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace onora::game_module {
    auto getpid() -> int {
        #if defined(_WIN32)
        return _getpid();
        #else
        return ::getpid();
        #endif
    }

    auto GameModuleImp::load(std::filesystem::path& p) -> bool {
        #if defined(__APPLE__) || !defined(_WIN32)
        unix_handle = ::dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
        if(unix_handle == nullptr) {
            const char* err = ::dlerror();
            std::println(stderr, "onora: failed to load game module from {}: {}", p.string(), err != nullptr ? err : "unknown error");
        }
        return unix_handle != nullptr;
        #else
        win_handle = LoadLibraryW(p.c_str());
        if(win_handle == nullptr) {
            std::println(stderr, "onora: failed to load game module from {}: {}", p.string(), onora::win32_utils::get_err(GetLastError()));
        }
        return win_handle != nullptr;
        #endif
    }
    auto GameModuleImp::get_sym(const char *sym_name) -> void* {
        #if defined(__APPLE__) || !defined(_WIN32)
        return ::dlsym(unix_handle, sym_name);
        #else
        return reinterpret_cast<void*>(GetProcAddress(win_handle, sym_name));
        #endif
    }
    auto GameModuleImp::is_loaded() const -> bool {
        #if defined(__APPLE__) || !defined(_WIN32)
        return unix_handle != nullptr;
        #else
        return win_handle != nullptr;
        #endif
    }
    void GameModuleImp::unload() {
        #if defined(__APPLE__) || !defined(_WIN32)
        if(unix_handle) ::dlclose(unix_handle);
        unix_handle = nullptr;
        #else
        if(!win_handle) return;
        bool res = FreeLibrary(win_handle);
        win_handle = nullptr;
        if(res) return;
        std::println(stderr, "onora: failed to unload game module: {}", onora::win32_utils::get_err(GetLastError()));
        #endif
    }
}