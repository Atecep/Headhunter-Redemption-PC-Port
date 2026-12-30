#include "app/app.h"
#include "hud_layout.h"
#include "controller_settings.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "mouse_camera.h"
#include "native_options.h"
#include "prompt_icons.h"
#include "typography.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {
// default.xbe 77d0d1fff682f719b36d6557b49f8b5f589062e9
constexpr uint32_t kWorldState = 0x2E915C;
constexpr uint32_t kStep = 0x340944;
constexpr uint32_t kIteration = 0x340974;

struct WorldClock {
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous{};
    uint32_t iteration{};
    uint32_t previousCap{};
    double error{};
    double phase{};
    bool betweenTicks{};
    float tickFraction = 1;

    float Advance(float original, uint32_t current, uint32_t cap, Clock::time_point now) {
        const double elapsed = std::chrono::duration<double>(now - previous).count();
        const bool discontinuity = previous == Clock::time_point{} ||
                                   current != iteration + 1 || previousCap != cap;
        const bool reset = discontinuity || elapsed > 2 * original;
        previousCap = cap;
        previous = now;
        iteration = current;

        // A state transition or loading stall must not become a physics step.
        // Keep exact paced intervals through small scheduler fluctuations.
        const double target = cap ? std::min<double>(original, 1.0 / cap) : original;
        // Consecutive slow renders still advance by target. Discarding the
        // partial tick on every stall would starve all discrete work.
        if (reset) error = 0;
        if (discontinuity) phase = 0;
        const double available = reset ? target : elapsed + error;
        double step = target;
        if (cap && 1.0f / cap >= original) {
            betweenTicks = false;
            return original;
        }
        if (cap && std::abs(available - target) < target / 2) {
            error = available - target;
        } else {
            // A very short catch-up frame can be smaller than the carried
            // scheduling error. Never advance the simulation backwards.
            step = std::min(available > 0 ? available : elapsed, double(original));
            error = 0;
        }

        // Continuous simulation uses seconds. The integer frame counter and
        // periodic jobs advance only when we cross a console tick boundary.
        const float delta = float(step);
        phase += double(delta) / original;
        betweenTicks = phase < 1;
        if (!betweenTicks) phase -= 1;
        return delta;
    }
};
thread_local WorldClock world;

// The automatic sweep at 0x81E10 visits 50 timer slots. The allocator
// overwrites this metadata on every reuse, including non-cinematic uses.
struct TrackTimer {
    bool cinematic{};
    double remainder{};
};
constexpr uint32_t kTimerCount = 50;
thread_local TrackTimer timers[kTimerCount];
}  // namespace

bool BetweenWorldTicks(X86Context&, uint8_t*) {
    return world.betweenTicks;
}

// The logic message pump runs before state dispatch in the same outer
// iteration. Sample once so both phases see the same step and tick boundary.
namespace {
struct PassStep {
    float seconds;
    bool intermediate;
};
thread_local PassStep sampled{};

// Mouse free-aim turn state scoped to a WorldPass.
// Separates exact per-frame yaw displacement from the brief animation hold that keeps
// the guest's turning/stepping clip ([actor+0x4FC]/[actor+0x570]) smooth across mouse
// polling gaps without adding extra rotation, deadzones, or coasting.
constexpr double kMouseTurnAnimHoldSec = 0.08;
struct MouseAimTurn {
    bool active = false;
    float angle_deg = 0.0f;
    float last_sign = 0.0f;
    std::chrono::steady_clock::time_point last_move{};

    void Reset() {
        active = false;
        angle_deg = 0.0f;
        last_sign = 0.0f;
        last_move = {};
    }
};
thread_local MouseAimTurn g_mouse_turn{};

template<typename Dispatch>
void WorldPass(X86Context& ctx, uint8_t* base, Dispatch dispatch) {
    const float original = X86_MEMF32(kStep);
    const auto iteration = X86_MEM32(kIteration);
    const auto cap = app::Get().fps_cap;
    if (!world.previousCap || world.iteration != iteration || world.previousCap != cap) {
        const float dt = world.Advance(original, iteration, cap, WorldClock::Clock::now());
        sampled = {dt, world.betweenTicks};
    }
    world.betweenTicks = sampled.intermediate;
    X86_MEMF32(kStep) = sampled.seconds;
    world.tickFraction = sampled.seconds / original;
    g_mouse_turn.active = false;
    g_mouse_turn.angle_deg = 0.0f;
    dispatch(ctx, base);
    g_mouse_turn.active = false;
    g_mouse_turn.angle_deg = 0.0f;
    world.tickFraction = 1;
    X86_MEMF32(kStep) = original;
    world.betweenTicks = false;
}
}  // namespace

namespace {
constexpr uint32_t kFileQueue = 0x365FA4;
constexpr uint32_t kFileQueueCount = kFileQueue + 0x10;
constexpr uint32_t kPriorityFileRequest = 0x365F81;
std::mutex fileWaitMutex;
std::condition_variable fileWork;
}  // namespace

// Both file request producers (0x7263A and 0x726DD) publish the entry
// before incrementing the count at 0x72571. Don't hold a host lock across
// guest allocation. Pair notification with the worker's check-to-wait gap.
X86_EXTERN_FUNC(__imp__sub_00072500);
X86_FUNC(sub_00072500) {
    const bool fileRequest = ctx.ecx == kFileQueue;
    __imp__sub_00072500(ctx, base);
    if (fileRequest) {
        std::lock_guard lock(fileWaitMutex);
        fileWork.notify_one();
    }
}

X86_EXTERN_FUNC(__imp__sub_001702A4);
X86_FUNC(sub_001702A4) {
    const bool filePoll = X86_MEM32(ctx.esp) == 0x72902 && X86_MEM32(ctx.esp + 4) == 0;
    // Keep the original non-alertable yield and kernel suspension point.
    __imp__sub_001702A4(ctx, base);
    if (!filePoll) return;

    // 0x728FC is also reached after some requests. Recheck both sources
    // before waiting. The priority path at 0x72711 has no enqueue signal,
    // so return to the guest loop periodically even without a notification.
    std::unique_lock lock(fileWaitMutex);
    if (!X86_MEM32(kFileQueueCount) && !X86_MEM8(kPriorityFileRequest))
        fileWork.wait_for(lock, std::chrono::milliseconds(1));
}

namespace {
constexpr uint32_t kMovie = 0x3942D8;
struct MovieService {
    std::chrono::steady_clock::time_point started{};
    uint32_t iteration{};
    unsigned extra{};
    bool overdue{};
};
thread_local MovieService movie;
}  // namespace

// Observe the guest's own millisecond comparison. At 0x14466C it checks
// the pending buffer. At 0x14473A it checks a successfully decoded picture
// (result 1), with the returned PTS still in the caller's stack local.
X86_EXTERN_FUNC(__imp__sub_0026C659);
X86_FUNC(sub_0026C659) {
    const auto caller = X86_MEM32(ctx.esp);
    __imp__sub_0026C659(ctx, base);
    if (ctx.esi != kMovie || (caller != 0x14466C && caller != 0x14473A)) return;
    const auto pts = caller == 0x14466C ? X86_MEM32(kMovie + 0x90) : X86_MEM32(ctx.esp + 8);
    // Allow ordinary frame pacing jitter. A fresh comparison supersedes
    // the previous one when both checks run in the same dispatch.
    movie.overdue = ctx.eax >= pts && ctx.eax - pts >= 40;
}

X86_EXTERN_FUNC(__imp__sub_00144620);
X86_FUNC(sub_00144620) {
    // Only the regular movie update, never the startup retry or manual clock.
    if (ctx.ecx != kMovie || X86_MEM32(ctx.esp) != 0x143D34 ||
        !X86_MEM8(0x394378) || X86_MEM32(kMovie + 0x40)) {
        __imp__sub_00144620(ctx, base);
        return;
    }

    // The title can dispatch twice per iteration. Share one budget and
    // never suppress an original call. A decode already started must finish.
    using Clock = std::chrono::steady_clock;
    const auto iteration = X86_MEM32(kIteration);
    if (movie.iteration != iteration) movie = {Clock::now(), iteration};
    const auto stack = ctx.esp;
    for (;;) {
        const auto previous = X86_MEM32(kMovie + 0x34);
        movie.overdue = false;
        __imp__sub_00144620(ctx, base);
        if (!movie.overdue || !ctx.eax || ctx.eax == previous ||
            !X86_MEM32(kMovie + 0x44) || X86_MEM32(kMovie + 0x94) ||
            movie.extra >= 3 || Clock::now() - movie.started >= std::chrono::milliseconds(40))
            break;

        // Reuse the unchanged return address and argument consumed by ret 4.
        // Each pass locks and releases its own target, keeps an early frame
        // pending and returns the most recent due surface to the caller.
        ++movie.extra;
        ctx.esp = stack;
        ctx.ecx = kMovie;
    }

    // 0x143D41 alternates texture handles independently of the returned
    // surface. Extra rotations can change parity. Match the two surface
    // slots populated from those handles at 0x14414B..0x14417D.
    if (movie.extra && ctx.eax) {
        auto& selector = X86_MEM32(0x394288);
        if (ctx.eax == X86_MEM32(kMovie + 0x28)) selector &= ~1u;
        else if (ctx.eax == X86_MEM32(kMovie + 0x2C)) selector |= 1u;
    }
}

// 0x16A570 selects the running logic event. Pausing replaces it with a
// different message at 0x16A600. Leave inactive and paused dispatch alone.
X86_EXTERN_FUNC(__imp__sub_0016A820);
X86_FUNC(sub_0016A820) {
    if (X86_MEM8(0x32FFD8) && X86_MEM32(0x394BA0) == X86_MEM32(0x394BC8) &&
        X86_MEM32(0x394BA0) != X86_MEM32(0x394BD8) && X86_MEMF32(kStep) > 0) {
        WorldPass(ctx, base, __imp__sub_0016A820);
    } else {
        __imp__sub_0016A820(ctx, base);
    }
}

X86_EXTERN_FUNC(__imp__sub_00054040);
X86_FUNC(sub_00054040) {
    const bool in_world = X86_MEM32(ctx.ecx) == kWorldState;
    mouse_camera::NoteWorldTick(in_world);
    if (in_world)
        WorldPass(ctx, base, __imp__sub_00054040);
    else
        __imp__sub_00054040(ctx, base);
}

void ObjectAnimationStep(X86Context& ctx, uint8_t* base) {
    X86_MEMF32(ctx.esp) *= world.tickFraction;
}

void ObjectAnimationEndTest(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[1].f[0] = X86_MEMF32(ctx.eax + 4) + X86_MEMF32(ctx.esi + 0x19C) * world.tickFraction;
}

// At the type-zero timer load, the prologue has reserved eight bytes
// and pushed ESI. Only the automatic sweep returns to 0x81E1B.
void WorldTimerQuantum(X86Context& ctx, uint8_t* base) {
    if (X86_MEM32(ctx.esp + 12) != 0x81E1B) return;
    // EDI is the sweep index, preserved by 0x81D40. Track evaluation runs
    // every render pass, including passes between discrete world ticks.
    if (ctx.edi < kTimerCount && timers[ctx.edi].cinematic) {
        auto& timer = timers[ctx.edi];
        const double delta = double(ctx.eax) * world.tickFraction + timer.remainder;
        ctx.eax = static_cast<uint32_t>(delta);
        timer.remainder = delta - ctx.eax;
    } else if (world.betweenTicks) {
        ctx.eax = 0;
    }
}

// A console tick retains (1 - gain) of the previous error. Fractional updates
// must retain the same proportion after 1 / fraction passes as one full tick.
static float FollowGainWith(float gain, float fraction) {
    if (fraction == 1 || gain <= 0 || gain >= 1) return gain;
    return -std::expm1(fraction * std::log1p(-gain));
}
static float FollowGain(float gain) {
    return FollowGainWith(gain, world.tickFraction);
}
static float ScaleDamp(float factor, float fraction) {
    if (fraction == 1 || factor <= 0) return factor;
    return std::pow(factor, fraction);
}

// RwFrameRotate(frame, axis, degrees, combine), before the call pushes EIP.
// Keep the guest's angle, local axis and combine mode at the console rate.
void PickupRotation(X86Context& ctx, uint8_t* base) {
    X86_MEMF32(ctx.esp + 8) *= world.tickFraction;
}

// Both HUD and cinematic dispatch can request this panel in one pass.
// The guest compares EAX with 0x33C448 and saves it when drawing.
void MessageDrawIteration(X86Context& ctx, uint8_t* base) {
    ctx.eax = X86_MEM32(kIteration);
}

void FrameStep0(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= world.tickFraction;
}
void FrameStep2(X86Context& ctx, uint8_t*) {
    ctx.xmm[2].f[0] *= world.tickFraction;
}
void FrameStep3(X86Context& ctx, uint8_t*) {
    ctx.xmm[3].f[0] *= world.tickFraction;
}
void FrameStepSt0(X86Context& ctx, uint8_t*) {
    X87_ST(0) *= world.tickFraction;
}

void CameraFollow(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] = FollowGain(ctx.xmm[0].f[0]);
}
void CameraFollow1(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] = FollowGain(ctx.xmm[1].f[0]);
}
void CameraFollow3(X86Context& ctx, uint8_t*) {
    ctx.xmm[3].f[0] = FollowGain(ctx.xmm[3].f[0]);
}
void CameraFollow6(X86Context& ctx, uint8_t*) {
    ctx.xmm[6].f[0] = FollowGain(ctx.xmm[6].f[0]);
}

// Active RT aiming camera (sub_00084890, vtable 0x2EB3EC).
void AimCameraExcessYaw(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return;
    const float excess = X86_MEMF32(ctx.esp + 0x14) - X86_MEMF32(ctx.edi + 0x4C);
    const float gain = X86_MEMF32(ctx.edi + 0x40);
    if (excess > 0.f && gain > 0.f && gain < 1.f) {
        ctx.xmm[0].f[0] = (gain * excess <= 0.5f)
            ? FollowGain(gain) * excess
            : 0.5f * world.tickFraction;
    } else {
        ctx.xmm[0].f[0] *= world.tickFraction;
    }
}
void AimCameraNudge0(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= FollowGain(0.1f) / 0.1f;
}
void AimCameraNudge2(X86Context& ctx, uint8_t*) {
    ctx.xmm[2].f[0] *= FollowGain(0.1f) / 0.1f;
}
bool AimCameraDistGain(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return false;
    X87_ST(0) *= FollowGain(X86_MEMF32(ctx.esp + 0x58));
    return true;
}

bool CameraPitchReturn(X86Context& ctx, uint8_t* base) {
    if (mouse_camera::UsingKeyboardMouse()) {
        ctx.xmm[0].f[0] = 0.0f;
        return true;
    }
    if (world.tickFraction == 1) return false;
    ctx.xmm[0].f[0] *= FollowGain(X86_MEMF32(0x2E4424));
    return true;
}

X86_EXTERN_FUNC(__imp__sub_00087150);
bool CameraMouseLook(X86Context& ctx, uint8_t* base) {
    float yaw_rad = 0.0f, pitch_rad = 0.0f, raw_dx = 0.0f, raw_dy = 0.0f;
    if (!mouse_camera::ConsumeCameraLook(yaw_rad, pitch_rad, raw_dx, raw_dy)) {
        return false;
    }
    bool moved = false;
    if (yaw_rad != 0.0f) {
        const uint32_t saved_esp = ctx.esp;
        const uint32_t saved_ecx = ctx.ecx;
        ctx.esp -= 8;
        X86_MEM32(ctx.esp) = 0;
        X86_MEMF32(ctx.esp + 4) = yaw_rad;
        ctx.ecx = ctx.esi;
        __imp__sub_00087150(ctx, base);
        ctx.esp = saved_esp;
        ctx.ecx = saved_ecx;
        moved = true;
    }
    if (pitch_rad != 0.0f) {
        X86_MEMF32(ctx.esi + 0x54) += pitch_rad;
        moved = true;
    }
    if (moved) {
        X86_MEM8(ctx.esp + 0x1F) = 1;
        static const bool trace = std::getenv("XBE_MOUSE_TRACE") != nullptr;
        if (trace) {
            LOGR("mouse camera 87A57: dx=%.2f dy=%.2f dYaw=%.5f dPitch=%.5f pitch=%.4f",
                 raw_dx, raw_dy, yaw_rad, pitch_rad, X86_MEMF32(ctx.esi + 0x54));
        }
    }
    return true;
}

void ScannerMouseLook(X86Context& ctx, uint8_t* base) {
    mouse_camera::NoteScannerTick();
    float yaw_rad = 0.0f, pitch_rad = 0.0f, raw_dx = 0.0f, raw_dy = 0.0f;
    if (!mouse_camera::ConsumeCameraLook(yaw_rad, pitch_rad, raw_dx, raw_dy)) {
        return;
    }
    X86_MEMF32(ctx.esp + 0x0C) = pitch_rad;
    X86_MEMF32(ctx.esp + 0x14) = yaw_rad;
}

void ControllerRadialDeadzone(X86Context& ctx, uint8_t* base) {
    // Preserve Phase 6.2 keyboard movement deadzone compensation untouched.
    if (mouse_camera::UsingKeyboardMouse()) return;
    const auto& cs = controller_settings::GetSettings();
    const int16_t raw_lx = int16_t(X86_MEM16(ctx.esi - 0xC6));
    const int16_t raw_ly = int16_t(X86_MEM16(ctx.esi - 0xC4));
    const int16_t raw_rx = int16_t(X86_MEM16(ctx.esi - 0xC2));
    const int16_t raw_ry = int16_t(X86_MEM16(ctx.esi - 0xC0));
    float lx = 0, ly = 0, rx = 0, ry = 0;
    controller_settings::ApplyRadialDeadzone(raw_lx, raw_ly, cs.left_deadzone, lx, ly);
    controller_settings::ApplyRadialDeadzone(raw_rx, raw_ry, cs.right_deadzone, rx, ry);
    X86_MEMF32(ctx.esi - 0xBC) = lx;
    X86_MEMF32(ctx.esi - 0xB8) = ly;
    X86_MEMF32(ctx.esi - 0xB4) = rx;
    X86_MEMF32(ctx.esi - 0xB0) = ry;
}

void ControllerCameraYaw(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= world.tickFraction;
    if (!mouse_camera::UsingKeyboardMouse()) {
        const auto& cs = controller_settings::GetSettings();
        ctx.xmm[0].f[0] *= cs.sens_x * (cs.invert_x ? -1.0f : 1.0f);
    }
}

bool ControllerCameraPitch(X86Context& ctx, uint8_t* base) {
    if (mouse_camera::UsingKeyboardMouse()) return false;
    const float ry = X86_MEMF32(ctx.esp + 0x18);
    if (ry != 0.0f) {
        const auto& cs = controller_settings::GetSettings();
        const float sign_y = cs.invert_y ? -1.0f : 1.0f;
        // Bypass the extra 50% vertical deadzone at 0x87A91.
        // Original full-deflection pitch scale: 2.0f (0x2E45D8) * 0.08f (0x2EB4F0) = 0.16f.
        X86_MEMF32(ctx.esi + 0x54) += ry * 0.16f * cs.sens_y * sign_y * world.tickFraction;
        X86_MEM8(ctx.esp + 0x1F) = 1;
    }
    return true;
}

static bool HasValidLockedTarget(const uint8_t* base) {
    // Read-only mirror of sub_0007D200 (0x7D203..0x7D2DC) without mutating target list.
    const uint32_t mgr = X86_MEM32(0x38B934);
    if (!mgr) return false;
    const uint32_t node = X86_MEM32(mgr + 0x14);
    if (!node || !X86_MEM32(node)) return false;
    const uint32_t type = X86_MEM32(node + 0x10);
    if (type == 0) return X86_MEM32(node + 0x28) != 0;
    if (type == 1) return X86_MEM32(node + 0x1C) != 0;
    return false;
}

static bool CanSwitchCombatTarget(const X86Context& ctx, const uint8_t* base) {
    // Exact mirror of 0xD9D64..0xD9DAE target-switch state filter.
    const uint32_t state = X86_MEM32(ctx.ebx + 0x2CC);
    if (state == 0) {
        const uint32_t sub = X86_MEM32(ctx.ebx + 0x2C8);
        return sub == 2 || sub == 4 || sub == 12 || sub == 13;
    }
    return state == 0x19 || state == 0x23 || state == 0x1E || state == 0x28 ||
           state == 0x38 || state == 0x36 || state == 0x0A || state == 0x0B;
}

static uint32_t ActiveCameraVtbl(const uint8_t* base) {
    const uint32_t mgr = X86_MEM32(0x38BF00);
    if (!mgr) return 0;
    const uint32_t cam = X86_MEM32(mgr + 0x1C);
    if (!cam) return 0;
    return X86_MEM32(cam);
}

static void ClearGuestTargetTapState(X86Context& ctx, uint8_t* base) {
    X86_MEM32(ctx.ebx + 0x6B8) = 0;
    X86_MEMF32(ctx.ebx + 0x6B4) = 0.0f;
    X86_MEMF32(ctx.ebx + 0x6B0) = 0.0f;
    X86_MEMF32(0x38CD80) = 0.0f;
}

static void PrimeGuestAimTurn(X86Context& ctx, uint8_t* base, float sign) {
    // Drive the original free-aim turning path (0xD9CBB..0xD9D64 -> 0xD896F / 0xD8BFF)
    // without the controller's 0.2s tap-vs-hold delay or deadzone.
    X86_MEMF32(ctx.ebx + 0x3D8) = sign;
    X86_MEMF32(ctx.ebx + 0x6B4) = 0.25f;
    X86_MEMF32(ctx.ebx + 0x6B0) = -sign;
}

void CombatTargetSwitch(X86Context& ctx, uint8_t* base) {
    static const bool trace = std::getenv("XBE_MOUSE_TRACE") != nullptr;
    static thread_local bool was_switching = false;
    if (!mouse_camera::UsingKeyboardMouse()) {
        was_switching = false;
        g_mouse_turn.Reset();
        return;
    }

    constexpr uint32_t kAimCameraVtbl = 0x2EB3EC;
    const uint32_t cam_vtbl = ActiveCameraVtbl(base);
    if (cam_vtbl != kAimCameraVtbl) {
        // Exploration (0x2EB4C4), scanner/sniper (0x2EB470), or other camera active:
        // leave pending mouse deltas untouched for CameraMouseLook / ScannerMouseLook.
        if (was_switching || g_mouse_turn.last_sign != 0.0f) {
            ClearGuestTargetTapState(ctx, base);
            was_switching = false;
        }
        g_mouse_turn.Reset();
        mouse_camera::LeaveTargetSwitch();
        return;
    }

    const bool has_target = HasValidLockedTarget(base);
    if (has_target) {
        if (g_mouse_turn.last_sign != 0.0f) {
            ClearGuestTargetTapState(ctx, base);
            g_mouse_turn.Reset();
        }
        const bool can_switch = CanSwitchCombatTarget(ctx, base);
        if (!can_switch) {
            // Target is still locked during a brief transition/recoil state (e.g. mid-switch).
            // Consume horizontal delta and preserve cooldown instead of leaking into free aim.
            mouse_camera::ConsumeTargetSwitchHold();
            was_switching = true;
            return;
        }
        float accum = 0.0f;
        bool entered = false;
        const int step = mouse_camera::ConsumeTargetSwitchStep(accum, entered);
        if (entered || !was_switching) {
            ClearGuestTargetTapState(ctx, base);
            was_switching = true;
        }
        if (step != 0) {
            // Inject a single discrete directional tap into the guest's combat targeting
            // axis ([ebx+0x3D8]). The following neutral step lets 0xD9C28 fire the switch.
            X86_MEMF32(ctx.ebx + 0x3D8) = float(step);
            if (trace) {
                LOGR("target switch 0xD9B7A: dir=%d (accum=%.1f)", step, accum);
            }
        }
        return;
    }

    // Active RT aiming camera with no valid locked target:
    // route horizontal mouse displacement through the original combat turning mechanism
    // (0xD9CBB..0xD9D64 -> 0xD896F / 0xD8BFF / 0xCADE7 / 0xCC036) so character
    // turning/stepping animations play naturally while AimTurnAngleEax/Ecx supplies
    // exact per-frame mouse yaw without double timestep scaling.
    if (was_switching) {
        ClearGuestTargetTapState(ctx, base);
        was_switching = false;
    }
    float yaw_rad = 0.0f, raw_dx = 0.0f;
    if (!mouse_camera::ConsumeAimFreeLookYaw(yaw_rad, raw_dx)) {
        g_mouse_turn.Reset();
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (yaw_rad != 0.0f) {
        constexpr float kRadToDeg = 57.29577951308232f;
        // Guest 0xD9D06 subtracts positive right-stick X from [ebx+0x6B0], so turning right
        // (+yaw_rad) uses a negative RwMatrixRotate angle around world up (0, 1, 0).
        const float angle_deg = -yaw_rad * kRadToDeg;
        const float sign = (angle_deg < 0.0f) ? 1.0f : -1.0f;
        g_mouse_turn.active = true;
        g_mouse_turn.angle_deg = angle_deg;
        g_mouse_turn.last_sign = sign;
        g_mouse_turn.last_move = now;
        PrimeGuestAimTurn(ctx, base, sign);
        if (trace) {
            LOGR("aim free look 0xD9B7A: dx=%.2f dYawDeg=%.3f sign=%.0f", raw_dx, angle_deg, sign);
        }
    } else if (g_mouse_turn.last_sign != 0.0f &&
               std::chrono::duration<double>(now - g_mouse_turn.last_move).count() <= kMouseTurnAnimHoldSec) {
        // Keep the turning/stepping animation active across brief mouse polling gaps
        // while applying exact zero rotation on stationary frames.
        g_mouse_turn.active = true;
        g_mouse_turn.angle_deg = 0.0f;
        PrimeGuestAimTurn(ctx, base, g_mouse_turn.last_sign);
    } else {
        if (g_mouse_turn.last_sign != 0.0f) {
            ClearGuestTargetTapState(ctx, base);
        }
        g_mouse_turn.Reset();
    }
}

bool CameraZoom(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return false;
    ctx.xmm[0].f[0] *= FollowGain(X86_MEMF32(0x2E43B4));
    return true;
}

bool CameraRecenter(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return false;
    X87_ST(0) *= FollowGain(X86_MEMF32(ctx.esp + 12));
    return true;
}

bool CameraAutoTurn(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return false;
    X87_ST(0) *= FollowGain(X86_MEMF32(ctx.ecx + 0x68));
    return true;
}

void CameraAvoidance(X86Context& ctx, uint8_t*) {
    X87_ST(0) *= world.tickFraction;
}

// Both StreamResource and ordinary tracks allocate their clock here.
// Keep the type-zero stall protection for the five-frame letterbox fade.
X86_EXTERN_FUNC(__imp__sub_00081B80);
X86_FUNC(sub_00081B80) {
    const bool cinematic = X86_MEM32(ctx.esp) == 0x89F8F;
    if (cinematic) X86_MEM32(ctx.esp + 4) = 0;
    __imp__sub_00081B80(ctx, base);
    if (ctx.eax < kTimerCount) timers[ctx.eax] = {cinematic, 0};
}

// XMM0 holds the authored integration factor for all three position axes.
// The following velocity update reuses that register for a full tick.
void ParticleMotionStep(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= world.tickFraction;
}

bool ParticleVelocityTick(X86Context& ctx, uint8_t* base) {
    if (world.betweenTicks) return true;
    ctx.xmm[0].f[0] = X86_MEMF32(0x2E615C);
    return false;
}

// The enemy list is refreshed every pass. Only the integer pulse and
// visibility ramps use cached per-tick increments. 0x38130 multiplies
// HUD+0x594 by the individual alpha of each of the 30 active slots.
X86_EXTERN_FUNC(__imp__sub_0003B220);
X86_FUNC(sub_0003B220) {
    static thread_local uint32_t lastTick;
    static thread_local bool initialized;
    const auto tick = X86_MEM32(0x34081C);
    const bool advance = !initialized || tick != lastTick;
    initialized = true;
    lastTick = tick;
    // Replace both one-time conversions (0x3B249 and 0x3B26D) with
    // the original 30 Hz values even if first entered at a higher cap.
    X86_MEM32(0x33C46C) |= 3;
    X86_MEM8(0x33C469) = advance ? 30 : 0;
    X86_MEM8(0x33C468) = advance ? 5 : 0;
    __imp__sub_0003B220(ctx, base);
}

// The HUD (0x3925A) and full Map (0x5689D) draw the same global
// oscillator. Consume a console tick only once, even on repeated draws.
// Both world and paused states already advance 0x34081C at console rate.
bool HoldMapPulse(X86Context&, uint8_t* base) {
    mouse_camera::NoteMapTick();
    static thread_local uint32_t lastTick;
    static thread_local bool initialized;
    const auto tick = X86_MEM32(0x34081C);
    if (initialized && tick == lastTick) return true;
    lastTick = tick;
    initialized = true;
    return false;
}

void MenuOverlayTick(X86Context&, uint8_t*) {
    mouse_camera::NoteMenuTick();
}

void PauseRootTick(X86Context&, uint8_t*) {
    mouse_camera::NotePauseRootTick();
}

void CodeBreakerTick(X86Context&, uint8_t*) {
    mouse_camera::NoteCodeBreakerTick();
}

// A looping UDSO can request several complete clip cycles per console tick.
// Interpolating the raw increment exposes those invisible cycles. Spread only
// the residual phase across renders, retaining wraps for RenderWare callbacks.
void LoopAnimationStep(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction == 1) return;
    const auto interpolator = X86_MEM32(ctx.eax);
    const float duration = X86_MEMF32(interpolator + 0x0C);
    const float advance = X86_MEMF32(ctx.esp);
    const float residual = duration > 0 && advance > duration
        ? std::fmod(advance, duration) : advance;
    X86_MEMF32(ctx.esp) = residual * world.tickFraction +
                           (world.betweenTicks ? 0.f : advance - residual);
}

void FrameStep1(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] *= world.tickFraction;
}

// These are clip-end lookahead distances (speed * seconds per tick * frames).
// Undo the fractional step only in the comparison, never in clip playback.
void BlendLead1(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] /= world.tickFraction;
}
void BlendLead2(X86Context& ctx, uint8_t*) {
    ctx.xmm[2].f[0] /= world.tickFraction;
}

static uint32_t FrameBits(uint32_t value) {
    return std::bit_cast<uint32_t>(std::bit_cast<float>(value) * world.tickFraction);
}

void FrameStepEax(X86Context& ctx, uint8_t*) { ctx.eax = FrameBits(ctx.eax); }
void FrameStepEcx(X86Context& ctx, uint8_t*) { ctx.ecx = FrameBits(ctx.ecx); }
void FrameStepEdx(X86Context& ctx, uint8_t*) { ctx.edx = FrameBits(ctx.edx); }

static uint32_t AimTurnAngleBits(uint32_t guest_bits) {
    if (g_mouse_turn.active) {
        // Direct mouse displacement in degrees — never multiply by world.tickFraction.
        return std::bit_cast<uint32_t>(g_mouse_turn.angle_deg);
    }
    return FrameBits(guest_bits);
}
void AimTurnAngleEax(X86Context& ctx, uint8_t*) { ctx.eax = AimTurnAngleBits(ctx.eax); }
void AimTurnAngleEcx(X86Context& ctx, uint8_t*) { ctx.ecx = AimTurnAngleBits(ctx.ecx); }

// The other two axes use memory operands on the add, unlike the X load.
void ActionPositionY(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[0].f[0] = X86_MEMF32(ctx.eax + 0x34) + X86_MEMF32(0x38C9C0) * world.tickFraction;
}
void ActionPositionZ(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[0].f[0] = X86_MEMF32(ctx.esi + 0x38) + X86_MEMF32(0x38C9C4) * world.tickFraction;
}

// ABAnimRotate reads its unsigned frame index before incrementing it.
// Recover the phase at the start of this pass, including on tick crossings.
void RotationPhase(X86Context& ctx, uint8_t*) {
    if (world.tickFraction != 1)
        X87_ST(0) += world.phase + (world.betweenTicks ? 0.0 : 1.0) - world.tickFraction;
}

void ReverseClumpTime(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[0].f[0] = X86_MEMF32(ctx.esi + 0x14) - X86_MEMF32(0x32B128) * world.tickFraction;
}

// Menu materials and colour pulses can run outside the active world.
// Multiple UI draws in one outer iteration share the same interval.
struct UiClockState {
    WorldClock clock{};
    float fraction = 1.f;
    bool betweenTicks = false;
};
static UiClockState& UpdateUiClock(uint8_t* base) {
    static thread_local UiClockState ui;
    const auto iteration = X86_MEM32(kIteration);
    const auto cap = app::Get().fps_cap;
    if (!ui.clock.previousCap || ui.clock.iteration != iteration || ui.clock.previousCap != cap) {
        const float tick = 1.f / 30;
        ui.fraction = ui.clock.Advance(tick, iteration, cap, WorldClock::Clock::now()) / tick;
        ui.betweenTicks = ui.clock.betweenTicks;
    }
    return ui;
}
static float InterfaceFraction(uint8_t* base) {
    return UpdateUiClock(base).fraction;
}
bool BetweenUiTicks(X86Context&, uint8_t* base) {
    return UpdateUiClock(base).betweenTicks;
}

// Aiming reticle smoothing filters in sub_00079EC0 (0x79FE0 / 0x7A1A2)
// load a per-tick exponential gain (ds:0x2E5E70) into XMM1/XMM2.
void ReticleGain1(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] = FollowGain(ctx.xmm[1].f[0]);
}
void ReticleGain2(X86Context& ctx, uint8_t*) {
    ctx.xmm[2].f[0] = FollowGain(ctx.xmm[2].f[0]);
}
// Aiming reticle deadzone damping (0.4f/tick at 0x7A0CC/0x7A0EC).
void ReticleDamp5(X86Context& ctx, uint8_t*) {
    ctx.xmm[5].f[0] *= ScaleDamp(0.4f, world.tickFraction) / 0.4f;
}
void ReticleDamp6(X86Context& ctx, uint8_t*) {
    ctx.xmm[6].f[0] *= ScaleDamp(0.4f, world.tickFraction) / 0.4f;
}

static void ScaleSpreadFactor(X86Context& ctx, float factor) {
    if (world.tickFraction != 1)
        X87_ST(0) *= ScaleDamp(factor, world.tickFraction) / factor;
}
void SpreadDecay90(X86Context& ctx, uint8_t*) { ScaleSpreadFactor(ctx, 0.9f); }
void SpreadRecover102(X86Context& ctx, uint8_t*) { ScaleSpreadFactor(ctx, 1.02f); }
void SpreadDecay9757(X86Context& ctx, uint8_t*) { ScaleSpreadFactor(ctx, 0.9757f); }
void SpreadDecay9554(X86Context& ctx, uint8_t*) { ScaleSpreadFactor(ctx, 0.9554f); }

static float FollowGainUi(float gain, uint8_t* base) {
    return FollowGainWith(gain, InterfaceFraction(base));
}

// A tick-gated consumer needs the guest quantum, even when called
// inside a fractional WorldPass. Leave all other timing hooks active.
template<typename Dispatch>
static void WithConsoleStep(X86Context& ctx, uint8_t* base, Dispatch dispatch) {
    const float saved = X86_MEMF32(kStep);
    if (world.tickFraction != 1) X86_MEMF32(kStep) = saved / world.tickFraction;
    dispatch(ctx, base);
    X86_MEMF32(kStep) = saved;
}

// 0x376F8 admits one message update per console tick. The text reveal
// (0x34E95) and timeout (0x377D9) both subtract kStep inside that guard.
X86_EXTERN_FUNC(__imp__sub_000376F0);
X86_FUNC(sub_000376F0) {
    WithConsoleStep(ctx, base, __imp__sub_000376F0);
}

// 0x7A3CC caches round(600 * kStep) once, including across cap changes.
// The two alpha writes at 0x7A409/43D already run once per console tick.
X86_EXTERN_FUNC(__imp__sub_0007A280);
X86_FUNC(sub_0007A280) {
    if (X86_MEM8(0x38B91C) & 1)
        __imp__sub_0007A280(ctx, base);
    else
        WithConsoleStep(ctx, base, __imp__sub_0007A280);
}

// Both panel directions and the parameter animator have pushed only ESI.
// Only the message panel call at 0x37739 is behind the tick guard.
static float UiRampFraction(const X86Context& ctx, uint8_t* base) {
    return X86_MEM32(ctx.esp + 4) == 0x3773E ? 1.f : InterfaceFraction(base);
}
void UiStep0(X86Context& ctx, uint8_t* base) {
    ctx.xmm[0].f[0] *= UiRampFraction(ctx, base);
}
void UiStepSt0(X86Context& ctx, uint8_t* base) {
    X87_ST(0) *= InterfaceFraction(base);
}
void UiFollow1(X86Context& ctx, uint8_t* base) {
    ctx.xmm[1].f[0] = FollowGainUi(ctx.xmm[1].f[0], base);
}
void UiFollowScale1(X86Context& ctx, uint8_t* base) {
    ctx.xmm[1].f[0] *= FollowGainUi(0.15f, base) / 0.15f;
}
void MotionBlurTarget(X86Context& ctx, uint8_t* base) {
    X87_ST(0) *= FollowGainUi(0.1f, base) / 0.1f;
}
void MotionBlurRetain(X86Context& ctx, uint8_t* base) {
    X87_ST(0) *= (1.f - FollowGainUi(0.1f, base)) / 0.9f;
}

void MenuMaterialStep(X86Context& ctx, uint8_t* base) {
    X86_MEMF32(ctx.esp) *= InterfaceFraction(base);
}

void PulseUp(X86Context& ctx, uint8_t* base) {
    ctx.xmm[0].f[0] -= X86_MEMF32(0x2E43B4) * (1 - InterfaceFraction(base));
}

void PulseDown(X86Context& ctx, uint8_t* base) {
    ctx.xmm[0].f[0] += X86_MEMF32(0x2E43B4) * (1 - InterfaceFraction(base));
}

// For an immediate memory add/sub the guest has already applied a whole
// increment. Keep the 30 Hz instruction result intact at full rate.
static void AdjustRamp(X86Context& ctx, float start, float delta, float fraction) {
    if (fraction != 1) ctx.xmm[0].f[0] = start + delta * fraction;
}

void CamTransitionStep(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.ebx + 0x1C), X86_MEMF32(0x2E5B20), world.tickFraction);
}
void UiPanelFadeDown(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.ecx + 0x74), -X86_MEMF32(ctx.ecx + 0x70), UiRampFraction(ctx, base));
}
void MapPanAddX(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x5C4), X86_MEMF32(0x2E4C90), InterfaceFraction(base));
}
void MapPanSubX(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x5C4), -X86_MEMF32(0x2E4C90), InterfaceFraction(base));
}
void MapPanSubY(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x5C8), -X86_MEMF32(0x2E4C90), InterfaceFraction(base));
}
void MapPanAddY(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x5C8), X86_MEMF32(0x2E4C90), InterfaceFraction(base));
}

void BlendForty(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x3C4), X86_MEMF32(0x2E45CC), world.tickFraction);
}
void BlendThirty(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x3C4), X86_MEMF32(0x2E5E8C), world.tickFraction);
}
void BlendQuarter(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.ebx + 0x3C4), X86_MEMF32(0x2E5628), world.tickFraction);
}
void LayerBlend(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(0x38CA90), X86_MEMF32(0x2E43B4), world.tickFraction);
}
void LayerEndTest(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[2].f[0] = ctx.xmm[1].f[0] + X86_MEMF32(0x2E43B4) * world.tickFraction;
}

void PoseGain0(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= FollowGain(0.5f) / 0.5f;
}
void PoseGain2(X86Context& ctx, uint8_t*) {
    ctx.xmm[2].f[0] *= FollowGain(0.5f) / 0.5f;
}

void PauseFade(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x630), X86_MEMF32(0x2E8BF0), InterfaceFraction(base));
}
void MenuFade(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0xA60), -X86_MEMF32(0x2E8BD8), InterfaceFraction(base));
}
void HudFade(X86Context& ctx, uint8_t* base) {
    AdjustRamp(ctx, X86_MEMF32(ctx.esi + 0x95C), -X86_MEMF32(0x2E5E70), InterfaceFraction(base));
}

// ABPeriodic converts seconds to a truncated integer duration once at setup.
// If spawned inside a fractional pass, divide by the original step instead.
void PeriodicInterval(X86Context& ctx, uint8_t* base) {
    if (world.tickFraction != 1)
        ctx.xmm[0].f[0] = X86_MEMF32(ctx.esi + 0x30) / (X86_MEMF32(kStep) / world.tickFraction);
}

void EmitterBrightness(X86Context& ctx, uint8_t* base) {
    if (!world.betweenTicks) return;
    const auto direction = X86_MEM8(ctx.esi + 0xDC);
    if (direction != 1 && direction != 2) return;
    const int rate = X86_MEM8(X86_MEM32(ctx.esi + 0x3C) + 0xF4);
    auto& brightness = ctx.xmm[1].f[0];
    const float next = std::clamp(brightness + (direction == 1 ? rate : -rate), 0.f, 100.f);
    brightness += (next - brightness) * float(world.phase);
}

// Phase 6.6: Intercept every glyph quad emitted by Font::DrawChar (0x35C48).
// Records high-resolution Xbox / PlayStation / KB+M icons and skips the original
// RwIm2DRenderPrimitive call (at 0x35C48 -> 0x35C4E) WITHOUT modifying the reused
// vertex buffer colors/alpha (zeroing [esi+0x13] poisons every subsequent glyph!).
bool DrawFontGlyph(X86Context& ctx, uint8_t* base) {
    const uint32_t font = ctx.edi;
    const uint32_t verts = ctx.esi;
    const uint32_t glyph = ctx.ebx & 0xFFu;
    if (!font || !verts) return false;
    const uint32_t idPtr = X86_MEM32(font + 0x10);
    if (!idPtr) return false;
    const char* fontId = reinterpret_cast<const char*>(base + idPtr);
    const uint8_t alpha = X86_MEM8(verts + 0x13);
    typography::NoteFontDraw(fontId, font, base);

    // 4 vertices at stride 0x1C (28 bytes): [v0: BL, v1: TL, v2: BR, v3: TR].
    const float x0 = X86_MEMF32(verts + 0x00);
    const float y0 = X86_MEMF32(verts + 0x20);
    const float x1 = X86_MEMF32(verts + 0x38);
    const float y1 = X86_MEMF32(verts + 0x04);

    const float dx = hud::anchor == hud::Anchor::Center || !app::Widescreen() ? 0.f :
        hud::promptOffset(app::TargetAspect() / (4.f / 3.f), hud::anchor);
    const bool recorded = prompt_icons::RecordGlyph(fontId, glyph, x0 + dx, y0, x1 + dx, y1, alpha);
    static const bool trace = std::getenv("HH_PROMPT_TRACE") != nullptr;
    if (trace && ((glyph >= 0x10 && glyph <= 0x1F) || glyph >= 0x80 || std::strcmp(fontId, "hud:6808") == 0)) {
        static int traceCount = 0;
        if (traceCount < 80) {
            ++traceCount;
            LOGR("prompt_trace: font=%s glyph=0x%02X alpha=%u rect=(%.1f,%.1f)-(%.1f,%.1f) rec=%d ctx=%d dev=%d",
                 fontId, glyph, unsigned(alpha), x0, y0, x1, y1, int(recorded),
                 int(mouse_camera::CurrentContext()), int(prompt_icons::ActiveDevice()));
        }
    }
    if (recorded) {
        // 0x35C4E immediately executes `add esp, 0x0C` to clean the 3 pushed DWORDs.
        return true;
    }
    return false;
}

// Phase 6.6: Replace static title-screen "PRESS START" call (0x5B18B) with dynamic prompt.
bool TitlePressStart(X86Context& ctx, uint8_t* base) {
    // At 0x5B18B, 6 DWORDs (24 bytes) are pushed; original [esp+0x17] alpha is now at [esp+0x2F].
    const uint8_t alpha = X86_MEM8(ctx.esp + 0x2F);
    if (prompt_icons::RecordTitlePressStart(320.0f, 280.0f, alpha)) {
        ctx.esp += 24;
        return true;
    }
    return false;
}

// Phase 6.6: Universal localization getter override (sub_00076DF0).
// Allocates a single persistent 64 KB guest-memory arena via the game's allocator
// (sub_000110D0) so adapted strings are always valid 32-bit guest pointers.
X86_EXTERN_FUNC(__imp__sub_00076DF0);
X86_EXTERN_FUNC(sub_000110D0);
namespace {
std::mutex g_loc_lock;
uint32_t g_loc_arena = 0;
uint32_t g_loc_used = 0;
constexpr uint32_t kLocArenaSize = 65536;
uint64_t g_loc_rev = 0;
std::unordered_map<std::string, uint32_t> g_loc_cache;

uint32_t AllocGuestString(X86Context& ctx, uint8_t* base, const std::string& text) {
    if (!g_loc_arena) {
        const uint32_t saved_eax = ctx.eax, saved_ecx = ctx.ecx, saved_edx = ctx.edx;
        // cdecl call to guest allocator sub_000110D0(kLocArenaSize) with dummy return addr.
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = kLocArenaSize;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        sub_000110D0(ctx, base);
        g_loc_arena = ctx.eax;
        ctx.esp += 4;
        ctx.eax = saved_eax;
        ctx.ecx = saved_ecx;
        ctx.edx = saved_edx;
        g_loc_used = 0;
        if (!g_loc_arena) return 0;
    }
    const uint32_t need = uint32_t(text.size() + 1);
    if (g_loc_used + need > kLocArenaSize) {
        // Wrap cleanly; active callers re-query on the next frame/transition.
        g_loc_used = 0;
        g_loc_cache.clear();
    }
    const uint32_t dst = g_loc_arena + g_loc_used;
    std::memcpy(base + dst, text.c_str(), need);
    g_loc_used += (need + 3u) & ~3u;
    return dst;
}
}  // namespace

X86_FUNC(sub_00076DF0) {
    const uint32_t locObj = ctx.ecx;
    const uint32_t keyPtr = X86_MEM32(ctx.esp + 4);
    const char* key = keyPtr ? reinterpret_cast<const char*>(base + keyPtr) : nullptr;
    __imp__sub_00076DF0(ctx, base);
    if (!key || !ctx.eax) return;

    const char* orig = reinterpret_cast<const char*>(base + ctx.eax);
    // Language code string is stored inline/via pointer on the localization object (fallback "en").
    const char* lang = "en";
    if (locObj) {
        const char* inlineLang = reinterpret_cast<const char*>(base + locObj + 0x04);
        if ((std::strncmp(inlineLang, "en", 2) == 0 ||
             std::strncmp(inlineLang, "fr", 2) == 0 ||
             std::strncmp(inlineLang, "de", 2) == 0 ||
             std::strncmp(inlineLang, "it", 2) == 0 ||
             std::strncmp(inlineLang, "es", 2) == 0) && inlineLang[2] == '\0') {
            lang = inlineLang;
        }
    }

    std::lock_guard lock(g_loc_lock);
    const uint64_t rev = prompt_icons::PromptRevision();
    if (rev != g_loc_rev) {
        g_loc_rev = rev;
        g_loc_used = 0;
        g_loc_cache.clear();
    }

    const std::string cacheKey = std::string(lang) + ":" + key;
    if (auto it = g_loc_cache.find(cacheKey); it != g_loc_cache.end()) {
        if (it->second) ctx.eax = it->second;
        return;
    }

    const std::string adapted = prompt_icons::AdaptLocalizedText(key, orig, lang);
    if (adapted.empty()) {
        g_loc_cache[cacheKey] = 0;
        return;
    }
    const uint32_t guestPtr = AllocGuestString(ctx, base, adapted);
    if (guestPtr) {
        g_loc_cache[cacheKey] = guestPtr;
        ctx.eax = guestPtr;
    }
}

// Phase 8.2: Shared native PC options menu hooks (Main Menu GSTitle+0xA0 and Pause GSMenu+0xEB4).
// Non-Options TitleMenu callers pass straight through to __imp__ unchanged.
X86_EXTERN_FUNC(__imp__sub_000583C0);
X86_FUNC(sub_000583C0) {
    const uint32_t gsMenu = ctx.ecx;
    if (gsMenu && X86_MEM32(gsMenu + 0x560) == 0x0Bu) {
        native_options::SyncPauseTabLock(base, gsMenu, false);
    }
    __imp__sub_000583C0(ctx, base);
    if (gsMenu && X86_MEM32(gsMenu + 0x560) != 0x0Bu) {
        native_options::SyncPauseTabLock(base, gsMenu, true);
    }
}

// Phase 8.6: Append Exit Game to the original GSTitle Main Menu ([GSTitle+0x54]).
X86_EXTERN_FUNC(__imp__sub_0005A800);
X86_FUNC(sub_0005A800) {
    const uint32_t gsTitle = ctx.ecx;
    __imp__sub_0005A800(ctx, base);
    native_options::OnMainMenuBuilt(ctx, base, gsTitle);
}

X86_EXTERN_FUNC(__imp__sub_0005F1D0);
X86_FUNC(sub_0005F1D0) {
    const uint32_t retAddr = X86_MEM32(ctx.esp);
    if (native_options::OnOpen(ctx, base, ctx.ecx, retAddr)) {
        ctx.esp += 4;
        return;
    }
    __imp__sub_0005F1D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0005EF80);
X86_FUNC(sub_0005EF80) {
    const uint32_t retAddr = X86_MEM32(ctx.esp);
    uint32_t result = 0xFFu;
    if (native_options::OnUpdate(ctx, base, ctx.ecx, retAddr, result)) {
        ctx.eax = result;
        ctx.esp += 4;
        return;
    }
    __imp__sub_0005EF80(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0005F200);
X86_FUNC(sub_0005F200) {
    const uint32_t retAddr = X86_MEM32(ctx.esp);
    if (native_options::OnRender(ctx, base, ctx.ecx, retAddr)) {
        ctx.esp += 8; // ret 0x04
        return;
    }
    __imp__sub_0005F200(ctx, base);
}
