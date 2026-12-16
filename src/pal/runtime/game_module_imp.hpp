#if defined(_WIN32)
#include <windows.h>
#undef MemoryBarrier
#undef min
#undef max
#endif
#include <filesystem>

namespace onora::game_module {
    int getpid();

    struct GameModuleImp {
        #if defined(__APPLE__) || !defined(_WIN32)
        void* unix_handle = nullptr;
        #else
        HMODULE win_handle = nullptr;
        #endif

        auto load(std::filesystem::path& p) -> bool;
        auto get_sym(const char *sym_name) -> void*;
        auto is_loaded() const -> bool;
        void unload();
    };
}