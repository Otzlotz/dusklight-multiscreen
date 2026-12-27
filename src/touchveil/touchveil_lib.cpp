#include "touchveil_lib.hpp"

#include "mods/service.hpp"
#include "mods/svc/host.h"
#include "mods/svc/log.hpp"

#include <dlfcn.h>
#include <sys/stat.h>

#include <cstdlib>
#include <filesystem>
#include <vector>

namespace dsc::touchveil {
namespace {

constexpr const char* kLibraryName = "libtouchveil.so";

void* g_handle = nullptr;
Lib g_lib;
bool g_loaded = false;
bool g_failed = false;
std::string g_why;

template <typename Fn>
bool sym(const char* name, Fn& out, bool required) {
    out = reinterpret_cast<Fn>(dlsym(g_handle, name));
    if (out == nullptr && required) {
        g_why = std::string(kLibraryName) + " has no " + name + " (too old?)";
        return false;
    }
    return true;
}

std::vector<std::string> candidates() {
    std::vector<std::string> out;
    if (const char* env = std::getenv("DUSKLIGHT_TOUCHVEIL_LIBRARY"); env != nullptr && *env) {
        out.emplace_back(env);
    }
    // HostService::native_dir is minor version 1; the desktop test host has no HostService.
    if (svc_host != nullptr && svc_host->header.minor_version >= 1 &&
        svc_host->native_dir != nullptr)
    {
        if (const char* dir = svc_host->native_dir(mod_ctx); dir != nullptr && *dir) {
            const std::filesystem::path bundled = std::filesystem::path(dir) / kLibraryName;
            std::error_code ec;
            if (std::filesystem::exists(bundled, ec)) {
                out.push_back(bundled.string());
            }
        }
    }
    out.emplace_back(kLibraryName);  // the system's search path
    return out;
}

}  // namespace

const Lib* load() {
    if (g_loaded) {
        return &g_lib;
    }
    if (g_failed) {
        return nullptr;
    }
    std::string tried;
    for (const std::string& path : candidates()) {
        // RTLD_LOCAL: libtouchveil's own Rust symbols stay out of the game's namespace.
        g_handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (g_handle != nullptr) {
            mods::log::info("touchveil: loaded {}", path);
            break;
        }
        const char* err = dlerror();
        tried += (tried.empty() ? "" : "; ") + std::string(err != nullptr ? err : path.c_str());
    }
    if (g_handle == nullptr) {
        g_failed = true;
        g_why = "libtouchveil not found (" + tried + ")";
        mods::log::warn("touchveil: {}", g_why);
        return nullptr;
    }
    Lib lib;
    g_lib = lib;
    const bool ok = sym("tv_open", g_lib.open, true) &&
                    sym("tv_submit_rgba", g_lib.submit_rgba, true) &&
                    sym("tv_poll_event", g_lib.poll_event, true) &&
                    sym("tv_is_shown", g_lib.is_shown, true) &&
                    sym("tv_close", g_lib.close, true) &&
                    sym("tv_last_error", g_lib.last_error, true) &&
                    sym("tv_version", g_lib.version, true) &&
                    sym("tv_set_button", g_lib.set_button, false) &&
                    sym("tv_remove_button", g_lib.remove_button, false) &&
                    sym("tv_is_connected", g_lib.is_connected, false) &&
                    sym("tv_screen_size", g_lib.screen_size, false);
    if (!ok) {
        mods::log::warn("touchveil: {}", g_why);
        dlclose(g_handle);
        g_handle = nullptr;
        g_lib = Lib{};
        g_failed = true;
        return nullptr;
    }
    g_loaded = true;
    g_why.clear();
    mods::log::info("touchveil: SDK interface version {}", g_lib.version());
    return &g_lib;
}

const std::string& why() {
    return g_why;
}

void unload() {
    if (g_handle != nullptr) {
        dlclose(g_handle);
        g_handle = nullptr;
    }
    g_lib = Lib{};
    g_loaded = false;
    g_failed = false;
    g_why.clear();
}

bool running() {
    const char* dir = std::getenv("XDG_RUNTIME_DIR");
    const std::string path = std::string(dir != nullptr && *dir ? dir : "/tmp") + "/touchveil.sock";
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
}

}  // namespace dsc::touchveil
