#include "host_services.hpp"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/gfx.h"
#include "mods/svc/hook.h"
#include "mods/svc/log.h"
#include "mods/svc/net.h"
#include "mods/svc/host.h"
#include "mods/svc/save.h"
#include "tracker/ap_tracker_api.h"
#include "tracker/tptracker_api.h"
#include "mods/svc/ui.h"
#include "mods/svc/window.h"

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

// The mod's globals. In a real mod these come from DEFINE_MOD()/IMPORT_SERVICE() in mod.cpp and
// the loader fills them in; mod.cpp is not part of this host, so they are defined here.
extern "C" {
ModContext* mod_ctx = nullptr;
}
const LogService* svc_log = nullptr;
const ConfigService* svc_config = nullptr;
const WindowService* svc_window = nullptr;
const GfxService* svc_gfx = nullptr;
const UiService* svc_ui = nullptr;
const HookService* svc_hook = nullptr;
const NetService* svc_net = nullptr;
const TpTrackerChecksService* svc_tptracker = nullptr;
// Optional in the mod and absent here, as in a Dusklight without the Archipelago checks mod or
// the save service: the tracker code must cope with both being NULL.
const ApTrackerService* svc_ap_tracker = nullptr;
const SaveService* svc_save = nullptr;
const HostService* svc_host = nullptr;

// The fake TPTracker service; installed into svc_tptracker by enable_fake_tptracker().
const TpTrackerChecksService* s_fakeTptracker = nullptr;

// The host's own errors (validation errors, failed presents) are counted here; the self-test
// requires zero.
int g_hostErrors = 0;

namespace host {
namespace {

WGPUStringView sv(const char* s) {
    return WGPUStringView{s, WGPU_STRLEN};
}

std::string to_string(WGPUStringView s) {
    if (s.data == nullptr) {
        return {};
    }
    return s.length == WGPU_STRLEN ? std::string(s.data) : std::string(s.data, s.length);
}

// ---------------------------------------------------------------------------------------------
// LogService
// ---------------------------------------------------------------------------------------------

void log_write(ModContext*, LogLevel level, const char* message) {
    static const char* const kNames[] = {"trace", "debug", "info", "warn", "error"};
    const int index = level >= LOG_LEVEL_TRACE && level <= LOG_LEVEL_ERROR ? level : 2;
    std::printf("[mod %s] %s\n", kNames[index], message);
    std::fflush(stdout);
}

// ---------------------------------------------------------------------------------------------
// ConfigService: typed vars in memory, optionally persisted as "name=value" lines.
// ---------------------------------------------------------------------------------------------

struct ConfigVar {
    std::string name;
    ConfigVarType type;
    bool b = false;
    int64_t i = 0;
    std::vector<std::pair<ConfigChangedFn, void*>> subscribers;
};

std::vector<ConfigVar> s_vars;  // handle = index + 1
std::map<std::string, std::string> s_saved;
std::filesystem::path s_configFile;

ConfigVar* find_var(ConfigVarHandle handle) {
    return handle >= 1 && handle <= s_vars.size() ? &s_vars[handle - 1] : nullptr;
}

void save_config() {
    if (s_configFile.empty()) {
        return;
    }
    for (const ConfigVar& v : s_vars) {
        s_saved[v.name] = v.type == CONFIG_VAR_BOOL ? (v.b ? "1" : "0") : std::to_string(v.i);
    }
    std::ofstream out(s_configFile);
    for (const auto& [name, value] : s_saved) {
        out << name << '=' << value << '\n';
    }
}

void load_config() {
    std::ifstream in(s_configFile);
    std::string line;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq != std::string::npos) {
            s_saved[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
}

ModResult config_register(ModContext*, const ConfigVarDesc* desc, ConfigVarHandle* out) {
    if (desc == nullptr || desc->name == nullptr || out == nullptr ||
        (desc->type != CONFIG_VAR_BOOL && desc->type != CONFIG_VAR_INT))
    {
        return MOD_INVALID_ARGUMENT;
    }
    for (const ConfigVar& v : s_vars) {
        if (v.name == desc->name) {
            return MOD_CONFLICT;
        }
    }
    ConfigVar var{desc->name, desc->type, desc->default_bool, desc->default_int, {}};
    // A saved value takes effect at registration without notifying, as in Dusklight.
    if (const auto it = s_saved.find(var.name); it != s_saved.end()) {
        var.b = it->second == "1";
        var.i = std::strtoll(it->second.c_str(), nullptr, 10);
    }
    s_vars.push_back(std::move(var));
    *out = s_vars.size();
    return MOD_OK;
}

template <typename T>
ModResult config_set(ConfigVarHandle handle, ConfigVarType type, T value) {
    ConfigVar* var = find_var(handle);
    if (var == nullptr || var->type != type) {
        return MOD_INVALID_ARGUMENT;
    }
    ConfigVarValue previous{sizeof(ConfigVarValue), type, var->b, var->i, 0.0, nullptr, 0};
    if constexpr (std::is_same_v<T, bool>) {
        if (var->b == value) {
            return MOD_OK;
        }
        var->b = value;
    } else {
        if (var->i == value) {
            return MOD_OK;
        }
        var->i = value;
    }
    save_config();
    const ConfigVarValue current{sizeof(ConfigVarValue), type, var->b, var->i, 0.0, nullptr, 0};
    // Copy: a callback may register more subscribers.
    const auto subscribers = var->subscribers;
    for (const auto& [callback, user] : subscribers) {
        callback(mod_ctx, handle, &current, &previous, user);
    }
    return MOD_OK;
}

ModResult config_get_bool(ModContext*, ConfigVarHandle handle, bool* out) {
    const ConfigVar* var = find_var(handle);
    if (var == nullptr || var->type != CONFIG_VAR_BOOL || out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    *out = var->b;
    return MOD_OK;
}

ModResult config_get_int(ModContext*, ConfigVarHandle handle, int64_t* out) {
    const ConfigVar* var = find_var(handle);
    if (var == nullptr || var->type != CONFIG_VAR_INT || out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    *out = var->i;
    return MOD_OK;
}

ModResult config_set_bool(ModContext*, ConfigVarHandle handle, bool value) {
    return config_set(handle, CONFIG_VAR_BOOL, value);
}

ModResult config_set_int(ModContext*, ConfigVarHandle handle, int64_t value) {
    return config_set(handle, CONFIG_VAR_INT, value);
}

ModResult config_subscribe(ModContext*, ConfigVarHandle handle, ConfigChangedFn callback,
    void* user, ConfigSubscriptionHandle* out) {
    ConfigVar* var = find_var(handle);
    if (var == nullptr || callback == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    var->subscribers.emplace_back(callback, user);
    if (out != nullptr) {
        *out = handle;
    }
    return MOD_OK;
}

// ---------------------------------------------------------------------------------------------
// UiService: the Mods panel is not shown; controls are only checked for being well formed.
// ---------------------------------------------------------------------------------------------

ModResult ui_pane_add_section(ModContext*, UiElementHandle, const char* title) {
    return title != nullptr && title[0] != '\0' ? MOD_OK : MOD_INVALID_ARGUMENT;
}

ModResult ui_pane_add_control(
    ModContext*, UiElementHandle, const UiControlDesc* desc, UiElementHandle* out) {
    if (desc == nullptr || desc->label == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    if (desc->binding == UI_BINDING_CONFIG_VAR && find_var(desc->config_var) == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    std::printf("[host] panel control: %s\n", desc->label);
    if (out != nullptr) {
        *out = 0;
    }
    return MOD_OK;
}

// ---------------------------------------------------------------------------------------------
// HookService::resolve: the symbol manifest maps names to addresses inside the game binary,
// which links SDL3 statically. Here SDL3 is linked into this host, so the same names resolve to
// the very same functions the mod would get in the game.
// ---------------------------------------------------------------------------------------------

ModResult hook_resolve(ModContext*, const char* symbol, void** out, HookSymbolFlags* flags) {
    static const std::map<std::string, void*> kSymbols = {
        {"SDL_AddEventWatch", reinterpret_cast<void*>(&SDL_AddEventWatch)},
        {"SDL_RemoveEventWatch", reinterpret_cast<void*>(&SDL_RemoveEventWatch)},
        {"SDL_GetWindowFromID", reinterpret_cast<void*>(&SDL_GetWindowFromID)},
        {"SDL_GetWindowTitle", reinterpret_cast<void*>(&SDL_GetWindowTitle)},
        {"SDL_GetWindows", reinterpret_cast<void*>(&SDL_GetWindows)},
        {"SDL_SetWindowFocusable", reinterpret_cast<void*>(&SDL_SetWindowFocusable)},
        {"SDL_free", reinterpret_cast<void*>(&SDL_free)},
    };
    if (flags != nullptr) {
        *flags = HookSymbolFlags{};
    }
    const auto it = symbol != nullptr ? kSymbols.find(symbol) : kSymbols.end();
    if (it == kSymbols.end() || out == nullptr) {
        return MOD_UNAVAILABLE;
    }
    *out = it->second;
    return MOD_OK;
}

// ---------------------------------------------------------------------------------------------
// NetService (TCP client streams only): what the randomizer tracker client uses. Non-blocking
// POSIX sockets, one event per poll_event, event data valid until the next poll, as in the SDK.
// ---------------------------------------------------------------------------------------------

struct NetConn {
    int fd = -1;
    bool connecting = true;
    void* userData = nullptr;
    std::string out;
};

std::map<NetHandle, NetConn> s_conns;
NetHandle s_nextConn = 1;
std::string s_netData;  // the last STREAM_DATA's bytes

void net_flush(NetConn& c) {
    while (!c.out.empty()) {
        const ssize_t n = ::send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
        if (n <= 0) {
            return;  // EAGAIN or an error; poll_event notices a dead socket
        }
        c.out.erase(0, static_cast<size_t>(n));
    }
}

ModResult net_connect(ModContext*, const NetConnectDesc* desc, NetHandle* out) {
    if (desc == nullptr || desc->endpoint == nullptr || out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    const std::string ep = desc->endpoint;
    const auto colon = ep.rfind(':');
    if (colon == std::string::npos) {
        return MOD_INVALID_ARGUMENT;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(std::atoi(ep.c_str() + colon + 1)));
    if (inet_pton(AF_INET, ep.substr(0, colon).c_str(), &addr.sin_addr) != 1) {
        return MOD_INVALID_ARGUMENT;  // this host resolves no names; the client uses a literal
    }
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return MOD_ERROR;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));  // EINPROGRESS expected
    const NetHandle h = s_nextConn++;
    s_conns[h] = NetConn{fd, true, desc->user_data, {}};
    *out = h;
    return MOD_OK;
}

ModResult net_poll_event(ModContext*, NetEvent* out) {
    if (out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    *out = NET_EVENT_INIT;
    for (auto it = s_conns.begin(); it != s_conns.end(); ++it) {
        NetConn& c = it->second;
        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(c.fd, &rd);
        FD_SET(c.fd, &wr);
        timeval tv{0, 0};
        if (select(c.fd + 1, &rd, &wr, nullptr, &tv) <= 0) {
            continue;
        }
        out->handle = it->first;
        out->user_data = c.userData;
        if (c.connecting) {
            if (!FD_ISSET(c.fd, &wr)) {
                continue;
            }
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(c.fd, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err != 0) {
                out->type = NET_EVENT_CLOSED;
                out->error = err == ECONNREFUSED ? NET_ERROR_REFUSED : NET_ERROR_NETWORK;
                out->error_message = err == ECONNREFUSED ? "connection refused" : "network error";
                ::close(c.fd);
                s_conns.erase(it);
                return MOD_OK;
            }
            c.connecting = false;
            out->type = NET_EVENT_CONNECTED;
            return MOD_OK;
        }
        net_flush(c);
        if (!FD_ISSET(c.fd, &rd)) {
            continue;
        }
        char buf[16384];
        const ssize_t n = ::recv(c.fd, buf, sizeof(buf), 0);
        if (n > 0) {
            s_netData.assign(buf, static_cast<size_t>(n));
            out->type = NET_EVENT_STREAM_DATA;
            out->data = s_netData.data();
            out->size = s_netData.size();
            return MOD_OK;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            out->type = NET_EVENT_CLOSED;  // peer closed (n == 0): a normal end
            out->error = n == 0 ? NET_ERROR_NONE : NET_ERROR_RESET;
            ::close(c.fd);
            s_conns.erase(it);
            return MOD_OK;
        }
    }
    return MOD_OK;  // NET_EVENT_NONE
}

ModResult net_send(ModContext*, NetHandle h, const void* data, size_t size) {
    const auto it = s_conns.find(h);
    if (it == s_conns.end() || it->second.connecting) {
        return MOD_INVALID_ARGUMENT;
    }
    it->second.out.append(static_cast<const char*>(data), size);
    net_flush(it->second);
    return MOD_OK;
}

ModResult net_close(ModContext*, NetHandle h) {
    const auto it = s_conns.find(h);
    if (it == s_conns.end()) {
        return MOD_INVALID_ARGUMENT;
    }
    ::close(it->second.fd);
    s_conns.erase(it);
    return MOD_OK;
}

// ---------------------------------------------------------------------------------------------
// WindowService: Dusklight's window.cpp, minus the per-mod bookkeeping.
// ---------------------------------------------------------------------------------------------

struct WindowSlot {
    SDL_Window* window = nullptr;
    WindowEventFn onEvent = nullptr;
    void* userData = nullptr;
    int graphicsRefs = 0;
};

std::map<WindowHandle, WindowSlot> s_windows;
WindowHandle s_nextWindow = 1;

WindowSlot* find_window(WindowHandle handle) {
    const auto it = s_windows.find(handle);
    return it != s_windows.end() ? &it->second : nullptr;
}

bool populate_info(SDL_Window* window, WindowInfo& info) {
    int x = 0, y = 0, w = 0, h = 0, pw = 0, ph = 0;
    if (!SDL_GetWindowPosition(window, &x, &y) || !SDL_GetWindowSize(window, &w, &h) ||
        !SDL_GetWindowSizeInPixels(window, &pw, &ph))
    {
        return false;
    }
    const auto flags = SDL_GetWindowFlags(window);
    info.x = x;
    info.y = y;
    info.width = static_cast<uint32_t>(w);
    info.height = static_cast<uint32_t>(h);
    info.pixel_width = static_cast<uint32_t>(pw);
    info.pixel_height = static_cast<uint32_t>(ph);
    info.display_scale = SDL_GetWindowDisplayScale(window);
    info.visible = (flags & SDL_WINDOW_HIDDEN) == 0u;
    info.focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0u;
    return true;
}

ModResult window_create(ModContext*, const WindowDesc* desc, WindowHandle* out) {
    if (out != nullptr) {
        *out = 0;
    }
    if (desc == nullptr || desc->struct_size < sizeof(WindowDesc) || out == nullptr ||
        desc->width == 0 || desc->height == 0)
    {
        return MOD_INVALID_ARGUMENT;
    }
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if ((desc->flags & WINDOW_FLAG_RESIZABLE) != 0u) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if ((desc->flags & WINDOW_FLAG_HIDDEN) != 0u) {
        flags |= SDL_WINDOW_HIDDEN;
    }
    if ((desc->flags & WINDOW_FLAG_BORDERLESS) != 0u) {
        flags |= SDL_WINDOW_BORDERLESS;
    }
    const SDL_PropertiesID props = SDL_CreateProperties();
    const auto x = desc->x == WINDOW_POSITION_UNDEFINED ? SDL_WINDOWPOS_UNDEFINED : desc->x;
    const auto y = desc->y == WINDOW_POSITION_UNDEFINED ? SDL_WINDOWPOS_UNDEFINED : desc->y;
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
        desc->title != nullptr ? desc->title : "mod window");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, desc->width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, desc->height);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
    SDL_Window* window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (window == nullptr) {
        std::printf("[host] create_window: %s\n", SDL_GetError());
        return MOD_ERROR;
    }
    const WindowHandle handle = s_nextWindow++;
    s_windows[handle] = WindowSlot{window, desc->on_event, desc->user_data, 0};
    *out = handle;
    std::printf("[host] window %llu created: \"%s\" %ux%u\n",
        static_cast<unsigned long long>(handle), desc->title, desc->width, desc->height);
    return MOD_OK;
}

ModResult window_destroy(ModContext*, WindowHandle handle) {
    WindowSlot* slot = find_window(handle);
    if (slot == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    if (slot->graphicsRefs != 0) {
        // Same rule as Dusklight: unregister the present target first.
        std::printf("[host] destroy_window refused: present target still attached\n");
        ++g_hostErrors;
        return MOD_CONFLICT;
    }
    SDL_DestroyWindow(slot->window);
    s_windows.erase(handle);
    std::printf("[host] window %llu destroyed\n", static_cast<unsigned long long>(handle));
    return MOD_OK;
}

ModResult window_show(ModContext*, WindowHandle handle) {
    WindowSlot* slot = find_window(handle);
    return slot == nullptr ? MOD_INVALID_ARGUMENT
                           : (SDL_ShowWindow(slot->window) ? MOD_OK : MOD_ERROR);
}

ModResult window_hide(ModContext*, WindowHandle handle) {
    WindowSlot* slot = find_window(handle);
    return slot == nullptr ? MOD_INVALID_ARGUMENT
                           : (SDL_HideWindow(slot->window) ? MOD_OK : MOD_ERROR);
}

ModResult window_set_title(ModContext*, WindowHandle handle, const char* title) {
    WindowSlot* slot = find_window(handle);
    return slot == nullptr || title == nullptr
               ? MOD_INVALID_ARGUMENT
               : (SDL_SetWindowTitle(slot->window, title) ? MOD_OK : MOD_ERROR);
}

ModResult window_set_size(ModContext*, WindowHandle handle, uint32_t w, uint32_t h) {
    WindowSlot* slot = find_window(handle);
    return slot == nullptr || w == 0 || h == 0
               ? MOD_INVALID_ARGUMENT
               : (SDL_SetWindowSize(slot->window, static_cast<int>(w), static_cast<int>(h))
                         ? MOD_OK
                         : MOD_ERROR);
}

ModResult window_get_info(ModContext*, WindowHandle handle, WindowInfo* out) {
    if (out == nullptr || out->struct_size < sizeof(WindowInfo)) {
        return MOD_INVALID_ARGUMENT;
    }
    *out = WindowInfo{sizeof(WindowInfo)};
    WindowSlot* slot = find_window(handle);
    if (slot == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    return populate_info(slot->window, *out) ? MOD_OK : MOD_ERROR;
}

// ---------------------------------------------------------------------------------------------
// GfxService (present targets only): Dusklight's gfx.cpp present path.
// ---------------------------------------------------------------------------------------------

Gpu s_gpu;

struct PresentTarget {
    WindowHandle window = 0;
    WGPUSurface surface = nullptr;
    GfxPresentFn render = nullptr;
    void* userData = nullptr;
    WGPUCompositeAlphaMode alphaMode = WGPUCompositeAlphaMode_Auto;
    bool configured = false;
    uint32_t width = 0;
    uint32_t height = 0;
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    bool failed = false;  // surface lost or invalid: push_present reports MOD_ERROR
    bool pending = false;
    unsigned char payload[GFX_INLINE_DRAW_PAYLOAD_SIZE] = {};
    size_t payloadSize = 0;
};

std::map<GfxPresentTargetHandle, PresentTarget> s_targets;
GfxPresentTargetHandle s_nextTarget = 1;

ModResult gfx_get_device_info(ModContext*, GfxDeviceInfo* out) {
    if (out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    *out = GFX_DEVICE_INFO_INIT;
    out->device = s_gpu.device;
    out->queue = s_gpu.queue;
    out->color_format = WGPUTextureFormat_BGRA8Unorm;
    out->instance = s_gpu.instance;
    out->adapter = s_gpu.adapter;
    return MOD_OK;
}

WGPUSurface create_window_surface(SDL_Window* window) {
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    void* display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    const auto xwindow = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    if (display == nullptr || xwindow == 0) {
        std::printf("[host] window has no X11 handle (this host supports X11 only)\n");
        return nullptr;
    }
    WGPUSurfaceSourceXlibWindow source = WGPU_SURFACE_SOURCE_XLIB_WINDOW_INIT;
    source.display = display;
    source.window = static_cast<uint64_t>(xwindow);
    WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
    desc.nextInChain = &source.chain;
    desc.label = sv("mod window surface");
    return wgpuInstanceCreateSurface(s_gpu.instance, &desc);
}

ModResult gfx_register_window_present_target(ModContext*, WindowHandle window,
    const GfxPresentTargetDesc* desc, GfxPresentTargetHandle* out) {
    if (out != nullptr) {
        *out = 0;
    }
    WindowSlot* slot = find_window(window);
    if (slot == nullptr || desc == nullptr || desc->render == nullptr || out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    int pw = 0, ph = 0;
    if (!SDL_GetWindowSizeInPixels(slot->window, &pw, &ph) || pw <= 0 || ph <= 0) {
        return MOD_UNAVAILABLE;  // as in Dusklight: no pixel size, no target
    }
    WGPUSurface surface = create_window_surface(slot->window);
    if (surface == nullptr) {
        return MOD_UNAVAILABLE;
    }
    PresentTarget target;
    target.window = window;
    target.surface = surface;
    target.render = desc->render;
    target.userData = desc->user_data;
    target.alphaMode = desc->preferred_alpha_mode;
    const GfxPresentTargetHandle handle = s_nextTarget++;
    s_targets[handle] = target;
    slot->graphicsRefs++;
    *out = handle;
    return MOD_OK;
}

ModResult gfx_unregister_present_target(ModContext*, GfxPresentTargetHandle handle) {
    const auto it = s_targets.find(handle);
    if (it == s_targets.end()) {
        return MOD_INVALID_ARGUMENT;
    }
    PresentTarget& target = it->second;
    if (target.configured) {
        wgpuSurfaceUnconfigure(target.surface);
    }
    wgpuSurfaceRelease(target.surface);
    if (WindowSlot* slot = find_window(target.window)) {
        slot->graphicsRefs--;
    }
    s_targets.erase(it);
    return MOD_OK;
}

ModResult gfx_push_present(
    ModContext*, GfxPresentTargetHandle handle, const void* payload, size_t size) {
    const auto it = s_targets.find(handle);
    if (it == s_targets.end() || size > GFX_INLINE_DRAW_PAYLOAD_SIZE) {
        return MOD_INVALID_ARGUMENT;
    }
    PresentTarget& target = it->second;
    if (target.failed) {
        return MOD_ERROR;
    }
    WindowSlot* slot = find_window(target.window);
    int pw = 0, ph = 0;
    if (slot == nullptr || !SDL_GetWindowSizeInPixels(slot->window, &pw, &ph) || pw <= 0 ||
        ph <= 0)
    {
        return MOD_UNAVAILABLE;
    }
    if (size != 0) {
        std::memcpy(target.payload, payload, size);
    }
    target.payloadSize = size;
    target.pending = true;
    return MOD_OK;
}

// Compute tasks (GfxService::push_compute): Dusklight records them on the frame encoder between
// two render passes; here they get an encoder of their own, submitted before the present targets
// each frame, which keeps the order the mod relies on (one frame's tasks are submitted before
// the next frame's run).
struct ComputeType {
    GfxComputeFn callback = nullptr;
    void* userData = nullptr;
};
struct ComputeTask {
    GfxComputeTypeHandle type = 0;
    unsigned char payload[GFX_INLINE_DRAW_PAYLOAD_SIZE] = {};
    size_t payloadSize = 0;
};
std::map<GfxComputeTypeHandle, ComputeType> s_computeTypes;
std::vector<ComputeTask> s_computeTasks;
GfxComputeTypeHandle s_nextComputeType = 1;

ModResult gfx_register_compute_type(
    ModContext*, const GfxComputeTypeDesc* desc, GfxComputeTypeHandle* out) {
    if (desc == nullptr || desc->callback == nullptr || out == nullptr) {
        return MOD_INVALID_ARGUMENT;
    }
    const GfxComputeTypeHandle handle = s_nextComputeType++;
    s_computeTypes[handle] = ComputeType{desc->callback, desc->user_data};
    *out = handle;
    return MOD_OK;
}

ModResult gfx_unregister_compute_type(ModContext*, GfxComputeTypeHandle handle) {
    if (s_computeTypes.erase(handle) == 0) {
        return MOD_INVALID_ARGUMENT;
    }
    std::erase_if(s_computeTasks, [handle](const ComputeTask& t) { return t.type == handle; });
    return MOD_OK;
}

ModResult gfx_push_compute(
    ModContext*, GfxComputeTypeHandle handle, const void* payload, size_t size) {
    if (s_computeTypes.find(handle) == s_computeTypes.end() ||
        size > GFX_INLINE_DRAW_PAYLOAD_SIZE || (size > 0 && payload == nullptr))
    {
        return MOD_INVALID_ARGUMENT;
    }
    ComputeTask task;
    task.type = handle;
    if (size != 0) {
        std::memcpy(task.payload, payload, size);
    }
    task.payloadSize = size;
    s_computeTasks.push_back(task);
    return MOD_OK;
}

void run_compute_tasks() {
    if (s_computeTasks.empty()) {
        return;
    }
    WGPUCommandEncoderDescriptor encoderDesc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(s_gpu.device, &encoderDesc);
    const GfxComputeContext context{sizeof(GfxComputeContext), s_gpu.device, s_gpu.queue, encoder,
        nullptr, nullptr, nullptr, nullptr};
    for (const ComputeTask& task : s_computeTasks) {
        const auto it = s_computeTypes.find(task.type);
        if (it != s_computeTypes.end()) {
            it->second.callback(
                mod_ctx, &context, task.payload, task.payloadSize, it->second.userData);
        }
    }
    s_computeTasks.clear();
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(s_gpu.queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
}

bool configure(PresentTarget& target, uint32_t width, uint32_t height) {
    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    if (wgpuSurfaceGetCapabilities(target.surface, s_gpu.adapter, &caps) != WGPUStatus_Success ||
        caps.formatCount == 0)
    {
        return false;
    }
    WGPUTextureFormat format = caps.formats[0];
    for (size_t i = 0; i < caps.formatCount; ++i) {
        if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm) {
            format = caps.formats[i];  // Dusklight prefers its own color format
        }
    }
    WGPUCompositeAlphaMode alpha = caps.alphaModes[0];
    for (size_t i = 0; i < caps.alphaModeCount; ++i) {
        if (caps.alphaModes[i] == target.alphaMode) {
            alpha = target.alphaMode;
        }
    }
    WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
    config.device = s_gpu.device;
    config.format = format;
    config.usage = WGPUTextureUsage_RenderAttachment;
    config.width = width;
    config.height = height;
    config.alphaMode = alpha;
    config.presentMode = WGPUPresentMode_Fifo;
    wgpuSurfaceConfigure(target.surface, &config);
    wgpuSurfaceCapabilitiesFreeMembers(caps);
    target.configured = true;
    target.width = width;
    target.height = height;
    target.format = format;
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------------------------

bool create_gpu(Gpu& gpu) {
    const WGPUInstanceFeatureName features[] = {WGPUInstanceFeatureName_TimedWaitAny};
    WGPUInstanceDescriptor instanceDesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
    instanceDesc.requiredFeatureCount = 1;
    instanceDesc.requiredFeatures = features;
    gpu.instance = wgpuCreateInstance(&instanceDesc);
    if (gpu.instance == nullptr) {
        std::printf("[host] wgpuCreateInstance failed\n");
        return false;
    }

    WGPURequestAdapterOptions adapterOptions = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    adapterOptions.backendType = WGPUBackendType_Vulkan;
    WGPURequestAdapterCallbackInfo adapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    adapterCallback.mode = WGPUCallbackMode_WaitAnyOnly;
    adapterCallback.callback = [](WGPURequestAdapterStatus status, WGPUAdapter adapter,
                                   WGPUStringView message, void* user, void*) {
        if (status != WGPURequestAdapterStatus_Success) {
            std::printf("[host] no adapter: %s\n", to_string(message).c_str());
        }
        *static_cast<WGPUAdapter*>(user) = adapter;
    };
    adapterCallback.userdata1 = &gpu.adapter;
    WGPUFutureWaitInfo wait{wgpuInstanceRequestAdapter(gpu.instance, &adapterOptions, adapterCallback)};
    wgpuInstanceWaitAny(gpu.instance, 1, &wait, UINT64_MAX);
    if (gpu.adapter == nullptr) {
        return false;
    }

    WGPUDeviceDescriptor deviceDesc = WGPU_DEVICE_DESCRIPTOR_INIT;
    deviceDesc.label = sv("desktop host device");
    deviceDesc.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType type,
                                                          WGPUStringView message, void*, void*) {
        std::printf("[host] WebGPU error %d: %s\n", static_cast<int>(type),
            to_string(message).c_str());
        ++g_hostErrors;
    };
    WGPURequestDeviceCallbackInfo deviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    deviceCallback.mode = WGPUCallbackMode_WaitAnyOnly;
    deviceCallback.callback = [](WGPURequestDeviceStatus status, WGPUDevice device,
                                  WGPUStringView message, void* user, void*) {
        if (status != WGPURequestDeviceStatus_Success) {
            std::printf("[host] no device: %s\n", to_string(message).c_str());
        }
        *static_cast<WGPUDevice*>(user) = device;
    };
    deviceCallback.userdata1 = &gpu.device;
    wait = WGPUFutureWaitInfo{wgpuAdapterRequestDevice(gpu.adapter, &deviceDesc, deviceCallback)};
    wgpuInstanceWaitAny(gpu.instance, 1, &wait, UINT64_MAX);
    if (gpu.device == nullptr) {
        return false;
    }
    gpu.queue = wgpuDeviceGetQueue(gpu.device);

    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(gpu.adapter, &info) == WGPUStatus_Success) {
        std::printf("[host] adapter: %s\n", to_string(info.device).c_str());
        wgpuAdapterInfoFreeMembers(info);
    }
    return true;
}

void destroy_gpu(Gpu& gpu) {
    if (gpu.queue != nullptr) {
        wgpuQueueRelease(gpu.queue);
    }
    if (gpu.device != nullptr) {
        wgpuDeviceRelease(gpu.device);
    }
    if (gpu.adapter != nullptr) {
        wgpuAdapterRelease(gpu.adapter);
    }
    if (gpu.instance != nullptr) {
        wgpuInstanceRelease(gpu.instance);
    }
    gpu = {};
}

void install_services(const Gpu& gpu, const std::filesystem::path& configFile) {
    s_gpu = gpu;
    s_configFile = configFile;
    if (!s_configFile.empty()) {
        load_config();
    }

    // Static tables, zero-initialised, with only the entries the desktop path calls. A call to
    // anything else is a null-pointer crash, which is the point: it shows up immediately.
    static LogService log{};
    log.header = SERVICE_HEADER(LogService, LOG_SERVICE_MAJOR, LOG_SERVICE_MINOR);
    log.write = log_write;

    static ConfigService config{};
    config.header = SERVICE_HEADER(ConfigService, CONFIG_SERVICE_MAJOR, CONFIG_SERVICE_MINOR);
    config.register_var = config_register;
    config.get_bool = config_get_bool;
    config.set_bool = config_set_bool;
    config.get_int = config_get_int;
    config.set_int = config_set_int;
    config.subscribe = config_subscribe;

    static WindowService window{};
    window.header = SERVICE_HEADER(WindowService, WINDOW_SERVICE_MAJOR, WINDOW_SERVICE_MINOR);
    window.create_window = window_create;
    window.destroy_window = window_destroy;
    window.show_window = window_show;
    window.hide_window = window_hide;
    window.set_title = window_set_title;
    window.set_size = window_set_size;
    window.get_info = window_get_info;

    static GfxService gfx{};
    gfx.header = SERVICE_HEADER(GfxService, GFX_SERVICE_MAJOR, GFX_SERVICE_MINOR);
    gfx.get_device_info = gfx_get_device_info;
    gfx.register_window_present_target = gfx_register_window_present_target;
    gfx.unregister_present_target = gfx_unregister_present_target;
    gfx.push_present = gfx_push_present;
    gfx.register_compute_type = gfx_register_compute_type;
    gfx.unregister_compute_type = gfx_unregister_compute_type;
    gfx.push_compute = gfx_push_compute;

    static UiService ui{};
    ui.header = SERVICE_HEADER(UiService, UI_SERVICE_MAJOR, UI_SERVICE_MINOR);
    ui.pane_add_section = ui_pane_add_section;
    ui.pane_add_control = ui_pane_add_control;

    static HookService hook{};
    hook.header = SERVICE_HEADER(HookService, HOOK_SERVICE_MAJOR, HOOK_SERVICE_MINOR);
    hook.resolve = hook_resolve;

    svc_log = &log;
    svc_config = &config;
    svc_window = &window;
    svc_gfx = &gfx;
    svc_ui = &ui;
    svc_hook = &hook;

    static NetService net{};
    net.header = SERVICE_HEADER(NetService, NET_SERVICE_MAJOR, NET_SERVICE_MINOR);
    net.connect = net_connect;
    net.poll_event = net_poll_event;
    net.send = net_send;
    net.close = net_close;
    svc_net = &net;

    // A stand-in for TPTracker's proposed checks service (tptracker_api.h): three checks in the
    // Forest Temple, one reachable, one not, one collected; installed only with --fake-tptracker.
    // HostService: only data_dir, a private folder under the system temp directory.
    static HostService hostSvc{};
    hostSvc.header = SERVICE_HEADER(HostService, HOST_SERVICE_MAJOR, HOST_SERVICE_MINOR);
    hostSvc.data_dir = [](ModContext*, const char** out) -> ModResult {
        static const std::string dir = [] {
            const auto p = std::filesystem::temp_directory_path() / "desktop_host_data";
            std::error_code ec;
            std::filesystem::create_directories(p, ec);
            return p.string();
        }();
        if (out == nullptr) {
            return MOD_INVALID_ARGUMENT;
        }
        *out = dir.c_str();
        return MOD_OK;
    };
    svc_host = &hostSvc;

    static TpTrackerChecksService tp{};
    tp.header = SERVICE_HEADER(TpTrackerChecksService, TPTRACKER_CHECKS_SERVICE_MAJOR,
        TPTRACKER_CHECKS_SERVICE_MINOR);
    tp.revision = [](ModContext*) -> uint32_t { return 1; };
    tp.stage_checks = [](ModContext*, const char* stage, TpTrackerCheck* out, uint32_t capacity,
                          uint32_t* outCount) -> ModResult {
        static const TpTrackerCheck kChecks[] = {
            {sizeof(TpTrackerCheck), "Forest Temple Entrance Vines Chest", 100.0f, 200.0f, 0,
                TPTRACKER_CHECK_ACCESSIBLE, {}},
            {sizeof(TpTrackerCheck), "Forest Temple Big Key Chest", -50.0f, 10.0f, 1,
                TPTRACKER_CHECK_INACCESSIBLE, {}},
            {sizeof(TpTrackerCheck), "Forest Temple Lobby Chest", 0.0f, 0.0f, 0,
                TPTRACKER_CHECK_OBTAINED, {}},
        };
        const uint32_t total = std::strcmp(stage, "D_MN05") == 0 ? 3u : 0u;
        for (uint32_t i = 0; i < total && i < capacity && out != nullptr; i++) {
            out[i] = kChecks[i];
        }
        *outCount = capacity == 0 ? total : std::min(total, capacity);
        return MOD_OK;
    };
    s_fakeTptracker = &tp;
}

bool pump_events() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
            return false;
        }
        SDL_Window* sdlWindow = SDL_GetWindowFromEvent(&event);
        if (sdlWindow == nullptr) {
            continue;
        }
        WindowEventType type;
        switch (event.type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            type = WINDOW_EVENT_CLOSE_REQUESTED;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            type = WINDOW_EVENT_RESIZED;
            break;
        case SDL_EVENT_WINDOW_MOVED:
            type = WINDOW_EVENT_MOVED;
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            type = WINDOW_EVENT_FOCUS_GAINED;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            type = WINDOW_EVENT_FOCUS_LOST;
            break;
        case SDL_EVENT_WINDOW_SHOWN:
            type = WINDOW_EVENT_SHOWN;
            break;
        case SDL_EVENT_WINDOW_HIDDEN:
            type = WINDOW_EVENT_HIDDEN;
            break;
        default:
            continue;
        }
        for (auto& [handle, slot] : s_windows) {
            if (slot.window != sdlWindow || slot.onEvent == nullptr) {
                continue;
            }
            WindowInfo info = WINDOW_INFO_INIT;
            populate_info(slot.window, info);
            const WindowEvent windowEvent{sizeof(WindowEvent), type, info.x, info.y, info.width,
                info.height, info.pixel_width, info.pixel_height, info.display_scale};
            const WindowEventFn callback = slot.onEvent;
            void* user = slot.userData;
            const WindowHandle h = handle;
            callback(mod_ctx, h, &windowEvent, user);
            break;  // the callback may have changed s_windows
        }
    }
    return true;
}

void run_present_tasks() {
    run_compute_tasks();
    for (auto& [handle, target] : s_targets) {
        if (!target.pending || target.failed) {
            continue;
        }
        target.pending = false;
        WindowSlot* slot = find_window(target.window);
        int pw = 0, ph = 0;
        if (slot == nullptr || !SDL_GetWindowSizeInPixels(slot->window, &pw, &ph) || pw <= 0 ||
            ph <= 0)
        {
            continue;
        }
        const auto width = static_cast<uint32_t>(pw);
        const auto height = static_cast<uint32_t>(ph);
        if (!target.configured || target.width != width || target.height != height) {
            if (!configure(target, width, height)) {
                std::printf("[host] surface configuration failed\n");
                target.failed = true;
                ++g_hostErrors;
                continue;
            }
        }
        WGPUSurfaceTexture surfaceTexture = WGPU_SURFACE_TEXTURE_INIT;
        wgpuSurfaceGetCurrentTexture(target.surface, &surfaceTexture);
        if (surfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
            surfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
        {
            target.configured = false;  // reconfigure next frame (resize in flight)
            continue;
        }
        WGPUTextureView view = wgpuTextureCreateView(surfaceTexture.texture, nullptr);
        WGPUCommandEncoderDescriptor encoderDesc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(s_gpu.device, &encoderDesc);

        const GfxPresentContext context{sizeof(GfxPresentContext), s_gpu.device, s_gpu.queue,
            encoder, surfaceTexture.texture, view, target.format, width, height, nullptr, nullptr,
            nullptr, nullptr};
        target.render(mod_ctx, &context, target.payload, target.payloadSize, target.userData);

        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
        wgpuQueueSubmit(s_gpu.queue, 1, &commands);
        wgpuSurfacePresent(target.surface);
        wgpuCommandBufferRelease(commands);
        wgpuCommandEncoderRelease(encoder);
        wgpuTextureViewRelease(view);
        wgpuTextureRelease(surfaceTexture.texture);
    }
    wgpuInstanceProcessEvents(s_gpu.instance);
}

void shutdown_services() {
    if (!s_computeTypes.empty()) {
        std::printf("[host] mod left a compute type registered\n");
        ++g_hostErrors;
        s_computeTypes.clear();
    }
    while (!s_targets.empty()) {
        std::printf("[host] mod left a present target registered\n");
        ++g_hostErrors;
        gfx_unregister_present_target(mod_ctx, s_targets.begin()->first);
    }
    for (auto& [handle, slot] : s_windows) {
        std::printf("[host] mod left a window open\n");
        ++g_hostErrors;
        SDL_DestroyWindow(slot.window);
    }
    s_windows.clear();
}

std::string config_dump() {
    std::ostringstream out;
    for (const ConfigVar& v : s_vars) {
        out << v.name << '=' << (v.type == CONFIG_VAR_BOOL ? (v.b ? "true" : "false")
                                                           : std::to_string(v.i))
            << ' ';
    }
    return out.str();
}

void enable_fake_tptracker() {
    svc_tptracker = s_fakeTptracker;
}

uint64_t find_config_var(const std::string& name) {
    for (size_t i = 0; i < s_vars.size(); ++i) {
        if (s_vars[i].name == name) {
            return i + 1;
        }
    }
    return 0;
}

bool mod_windows_unfocusable() {
    if (s_windows.empty()) {
        return false;
    }
    for (const auto& [handle, slot] : s_windows) {
        if ((SDL_GetWindowFlags(slot.window) & SDL_WINDOW_NOT_FOCUSABLE) == 0u) {
            return false;
        }
    }
    return true;
}

size_t live_window_count() {
    return s_windows.size();
}

}  // namespace host
