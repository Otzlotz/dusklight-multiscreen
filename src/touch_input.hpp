#pragma once

// Touch input for the second screen, whatever it comes from: the desktop window's mouse and
// fingers (desktop_mouse.cpp) or a Touchveil touch app (touchveil/touchveil_screen.cpp). Both
// end up as the same few events the companion understands (mod.cpp pump_input):
// dusk::companion::touchEvent for one pointer, pinchZoom for two fingers and wheelEvent for the
// mouse wheel.
//
// FingerGestures is the converter from raw fingers (ids, positions) to those events. The
// companion has one pointer, so the rules are:
//   - the first finger is the pointer: down, move, up;
//   - a second finger turns the gesture into a pinch: the pointer's press is cancelled (no tap,
//     no pan) and the two fingers' spread comes out as zoom factors about their middle;
//   - more fingers are ignored, and after a pinch nothing happens until every finger is up;
//   - a finger taken back by its source (Touchveil's panel gesture) cancels the press.
// Header-only, no dependencies: tested on the host (tests/touch_input_test.cpp).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dsc::input {

struct TouchEvent {
    int action;     // kDown, kMove, kUp, kCancel, kWheel or kPinch
    float u;        // 0..1 across the picture as drawn (not the window: it can be letterboxed)
    float v;
    float notches;  // kWheel: wheel notches, positive away from the user; kPinch: zoom factor
};

inline constexpr int kDown = 0;
inline constexpr int kMove = 1;
inline constexpr int kUp = 2;
// The press ended without being a release (a pinch took over, the source took the finger back).
inline constexpr int kCancel = 3;
inline constexpr int kWheel = 4;
// Two-finger pinch: `notches` carries the zoom factor since the last event (>1 spreads).
inline constexpr int kPinch = 5;

class FingerGestures {
public:
    // Width over height of the picture the positions are normalised to, so that a pinch measures
    // real distances (a finger moving across a 32:9 picture is not the same as one moving down).
    void set_aspect(float widthOverHeight) {
        m_aspect = widthOverHeight > 0.0f ? widthOverHeight : 1.0f;
    }

    // Positions are 0..1 across the picture. Events are appended to `out`.
    void down(uint64_t id, float u, float v, std::vector<TouchEvent>& out) {
        if (find(id) != kNone) {
            move(id, u, v, out);
            return;
        }
        if (m_count == 0) {
            m_pinched = false;
        }
        if (m_count >= 2 || m_pinched) {
            ++m_ignored;  // a third finger, or one after a pinch: not part of anything
            return;
        }
        m_fingers[m_count++] = Finger{id, u, v};
        if (m_count == 1) {
            m_pressed = true;
            out.push_back(TouchEvent{kDown, u, v, 0.0f});
            return;
        }
        // Second finger: the pointer's press becomes a pinch.
        if (m_pressed) {
            m_pressed = false;
            out.push_back(TouchEvent{kCancel, 0.0f, 0.0f, 0.0f});
        }
        m_pinched = true;
        m_pinchDist = distance();
    }

    void move(uint64_t id, float u, float v, std::vector<TouchEvent>& out) {
        const size_t at = find(id);
        if (at == kNone) {
            return;
        }
        if (m_fingers[at].u == u && m_fingers[at].v == v) {
            return;
        }
        m_fingers[at].u = u;
        m_fingers[at].v = v;
        if (m_count == 2) {
            const float d = distance();
            if (m_pinchDist > kMinPinchDist && d > kMinPinchDist) {
                const float mu = (m_fingers[0].u + m_fingers[1].u) * 0.5f;
                const float mv = (m_fingers[0].v + m_fingers[1].v) * 0.5f;
                if (!out.empty() && out.back().action == kPinch) {
                    // Coalesce: factors multiply, the latest middle counts.
                    out.back() = TouchEvent{kPinch, mu, mv, out.back().notches * (d / m_pinchDist)};
                } else {
                    out.push_back(TouchEvent{kPinch, mu, mv, d / m_pinchDist});
                }
            }
            m_pinchDist = d;
            return;
        }
        if (m_pressed) {
            if (!out.empty() && out.back().action == kMove) {
                out.back() = TouchEvent{kMove, u, v, 0.0f};  // only the latest position matters
            } else {
                out.push_back(TouchEvent{kMove, u, v, 0.0f});
            }
        }
    }

    // `u`, `v` < 0 lifts the finger where it last was.
    void up(uint64_t id, float u, float v, std::vector<TouchEvent>& out) {
        const size_t at = find(id);
        if (at == kNone) {
            release_ignored();
            return;
        }
        if (u < 0.0f || v < 0.0f) {
            u = m_fingers[at].u;
            v = m_fingers[at].v;
        }
        if (m_pressed && m_count == 1) {
            m_pressed = false;
            out.push_back(TouchEvent{kUp, u, v, 0.0f});
        }
        remove(at);
    }

    // The source took the finger back: it did not end as a release.
    void cancel(uint64_t id, std::vector<TouchEvent>& out) {
        const size_t at = find(id);
        if (at == kNone) {
            release_ignored();
            return;
        }
        if (m_pressed && m_count == 1) {
            m_pressed = false;
            out.push_back(TouchEvent{kCancel, 0.0f, 0.0f, 0.0f});
        }
        remove(at);
    }

    // Every finger gone at once (the picture was hidden, the source went away).
    void cancel_all(std::vector<TouchEvent>& out) {
        if (m_pressed) {
            out.push_back(TouchEvent{kCancel, 0.0f, 0.0f, 0.0f});
        }
        m_pressed = false;
        m_pinched = false;
        m_count = 0;
        m_ignored = 0;
    }

    bool active() const { return m_count > 0; }
    bool pinching() const { return m_pinched && m_count > 0; }

private:
    struct Finger {
        uint64_t id;
        float u;
        float v;
    };
    static constexpr size_t kNone = ~size_t{0};
    // In picture heights: below this the two fingers are on top of each other and a ratio of
    // their distances is noise.
    static constexpr float kMinPinchDist = 0.002f;

    size_t find(uint64_t id) const {
        for (size_t i = 0; i < m_count; ++i) {
            if (m_fingers[i].id == id) {
                return i;
            }
        }
        return kNone;
    }

    void remove(size_t at) {
        m_fingers[at] = m_fingers[--m_count];
    }

    void release_ignored() {
        if (m_ignored > 0) {
            --m_ignored;
        }
    }

    float distance() const {
        const float dx = (m_fingers[0].u - m_fingers[1].u) * m_aspect;
        const float dy = m_fingers[0].v - m_fingers[1].v;
        return std::sqrt(dx * dx + dy * dy);
    }

    Finger m_fingers[2] = {};
    size_t m_count = 0;
    size_t m_ignored = 0;
    bool m_pressed = false;  // the pointer is down (one finger, no pinch)
    bool m_pinched = false;  // this gesture became a pinch: no pointer until every finger is up
    float m_pinchDist = 0.0f;
    float m_aspect = 1.0f;
};

}  // namespace dsc::input
