#include "tracker_client.hpp"

#include "mods/service.hpp"
#include "mods/svc/log.hpp"
#include "mods/svc/net.h"

#include <chrono>
#include <string>

namespace dsc::tracker {
namespace {

using Clock = std::chrono::steady_clock;

// Retry pacing: quick while the tracker is still reading the game files (it reports progress),
// slow while nothing answers (most players do not have it installed).
constexpr auto kRetryReading = std::chrono::seconds(3);
constexpr auto kRetryAbsent = std::chrono::seconds(15);
constexpr auto kRequestTimeout = std::chrono::seconds(20);
// /check-places for the whole game is a few hundred KiB; refuse anything absurd.
constexpr std::size_t kMaxReply = 8u * 1024u * 1024u;

bool g_enabled = true;
int g_port = kDefaultPort;

NetHandle g_conn = 0;
std::string g_reply;
Clock::time_point g_requestStarted;
Clock::time_point g_nextAttempt;  // default: epoch, i.e. right away
bool g_loggedAbsent = false;

bool g_have = false;  // places received and complete
StagePlaces g_places;

void close_connection() {
    if (g_conn != 0 && svc_net != nullptr) {
        svc_net->close(mod_ctx, g_conn);
    }
    g_conn = 0;
    g_reply.clear();
}

void schedule(Clock::duration after) {
    g_nextAttempt = Clock::now() + after;
}

void start_request() {
    std::string endpoint = "127.0.0.1:" + std::to_string(g_port);
    NetConnectDesc desc = NET_CONNECT_DESC_INIT;
    desc.endpoint = endpoint.c_str();
    desc.connect_timeout_ms = 3000;
    if (svc_net->connect(mod_ctx, &desc, &g_conn) != MOD_OK) {
        g_conn = 0;
        schedule(kRetryAbsent);
        return;
    }
    g_reply.clear();
    g_requestStarted = Clock::now();
}

// The whole reply is in (or the stream closed): use it if it is a complete, valid answer.
void finish(bool closed) {
    const HttpResponse res = parse_http_response(g_reply, closed);
    if (!res.complete) {
        if (closed) {
            close_connection();
            schedule(kRetryAbsent);
        }
        return;
    }
    close_connection();
    if (res.status != 200) {
        schedule(kRetryAbsent);  // an old tracker version, or something else on that port
        return;
    }
    bool done = false;
    StagePlaces places;
    if (!parse_check_places(res.body, &done, places)) {
        schedule(kRetryAbsent);
        return;
    }
    if (!done) {
        schedule(kRetryReading);  // the tracker is still reading the game files
        return;
    }
    g_places = std::move(places);
    g_have = true;
    mods::log::info("randomizer tracker: {} stages with checks", g_places.size());
}

void handle(const NetEvent& ev) {
    if (ev.handle != g_conn || g_conn == 0) {
        return;
    }
    switch (ev.type) {
    case NET_EVENT_CONNECTED: {
        const std::string req = build_get_request("/check-places");
        if (svc_net->send(mod_ctx, g_conn, req.data(), req.size()) != MOD_OK) {
            close_connection();
            schedule(kRetryAbsent);
        }
        g_loggedAbsent = false;
        break;
    }
    case NET_EVENT_STREAM_DATA:
        if (g_reply.size() + ev.size > kMaxReply) {
            close_connection();
            schedule(kRetryAbsent);
            break;
        }
        g_reply.append(static_cast<const char*>(ev.data), ev.size);
        finish(false);
        break;
    case NET_EVENT_CLOSED:
        // The handle is invalid once CLOSED is returned: forget it before finishing.
        g_conn = 0;
        if (ev.error != NET_ERROR_NONE && g_reply.empty()) {
            if (!g_loggedAbsent) {
                mods::log::info("randomizer tracker not reachable on port {} ({}); retrying "
                                "quietly", g_port, ev.error_message);
                g_loggedAbsent = true;
            }
            schedule(kRetryAbsent);
            break;
        }
        finish(true);  // a reply without Content-Length ends here
        g_reply.clear();
        break;
    default:
        break;
    }
}

}  // namespace

void update() {
    if (svc_net == nullptr) {
        return;  // optional service missing on this host
    }
    // Drain this mod's network events every frame, enabled or not, so nothing piles up.
    NetEvent ev = NET_EVENT_INIT;
    while (svc_net->poll_event(mod_ctx, &ev) == MOD_OK && ev.type != NET_EVENT_NONE) {
        handle(ev);
        ev = NET_EVENT_INIT;
    }
    if (!g_enabled || g_have) {
        if (g_conn != 0) {
            close_connection();
        }
        return;
    }
    if (g_conn != 0) {
        if (Clock::now() - g_requestStarted > kRequestTimeout) {
            close_connection();
            schedule(kRetryAbsent);
        }
        return;
    }
    if (Clock::now() >= g_nextAttempt) {
        start_request();
    }
}

void shutdown() {
    close_connection();
}

bool enabled() {
    return g_enabled;
}

void set_enabled(bool enabled) {
    g_enabled = enabled;
}

void set_port(int port) {
    if (port > 0 && port < 65536 && port != g_port) {
        g_port = port;
        g_have = false;  // a different tracker instance: fetch again
        g_places.clear();
        close_connection();
        g_nextAttempt = {};
    }
}

bool available() {
    return g_have;
}

const std::vector<CheckPlace>* places_for(const char* stage) {
    if (!g_have || stage == nullptr) {
        return nullptr;
    }
    const auto it = g_places.find(stage);
    return it != g_places.end() && !it->second.empty() ? &it->second : nullptr;
}

}  // namespace dsc::tracker
