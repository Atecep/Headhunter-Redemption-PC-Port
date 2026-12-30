// Standalone title hook regression. No guest image or SDL device required.
#include "../src/game/hooks.cpp"
#include <cassert>
#include <cstdlib>

namespace logx {
void Write(Level, const char*, ...) {}
}
namespace mouse_camera {
void NoteWorldTick(bool) {}
void NoteScannerTick() {}
void NoteMapTick() {}
void NoteMenuTick() {}
void NotePauseRootTick() {}
void NoteCodeBreakerTick() {}
bool UsingKeyboardMouse() { return false; }
bool ConsumeCameraLook(float&, float&, float&, float&) { return false; }
bool ConsumeAimFreeLookYaw(float&, float&) { return false; }
void LeaveTargetSwitch() {}
void ConsumeTargetSwitchHold() {}
int ConsumeTargetSwitchStep(float&, bool&) { return 0; }
InputContext CurrentContext() { return InputContext::Gameplay; }
}
namespace controller_settings {
static Settings s;
Settings& GetSettings() { return s; }
void ApplyRadialDeadzone(int16_t, int16_t, int, float& x, float& y) { x = y = 0; }
}
namespace prompt_icons {
bool RecordGlyph(const char*, uint32_t, float, float, float, float, uint8_t) { return false; }
bool RecordTitlePressStart(float, float, uint8_t) { return false; }
uint64_t PromptRevision() { return 0; }
std::string AdaptLocalizedText(const char*, const char*, const char*) { return {}; }
Device ActiveDevice() { return Device::Xbox360; }
}
namespace gpu {
bool Describe(uint32_t, TextureDesc&) { return false; }
}
X86_FUNC(__imp__sub_00087150) {}
X86_FUNC(__imp__sub_00076DF0) {}
X86_FUNC(sub_000110D0) { ctx.eax = 0; }

#ifdef _WIN32
// lld-link resolves references from unused hooks before discarding them.
// The world timing harness must never enter those hooks.
namespace native_options {
void SyncPauseTabLock(uint8_t*, uint32_t, bool) { std::abort(); }
void AppendMainMenuExit(X86Context&, uint8_t*, uint32_t) { std::abort(); }
bool OnOpen(X86Context&, uint8_t*, uint32_t, uint32_t) { std::abort(); }
bool OnUpdate(X86Context&, uint8_t*, uint32_t, uint32_t, uint32_t&) { std::abort(); }
bool OnRender(X86Context&, uint8_t*, uint32_t, uint32_t) { std::abort(); }
}
// File worker and XMV guest routines are outside this harness.
X86_FUNC(__imp__sub_00072500) { std::abort(); }
X86_FUNC(__imp__sub_001702A4) { std::abort(); }
X86_FUNC(__imp__sub_0026C659) { std::abort(); }
X86_FUNC(__imp__sub_00144620) { std::abort(); }

X86_FUNC(__imp__sub_000583C0) { std::abort(); }
X86_FUNC(__imp__sub_0005A800) { std::abort(); }
X86_FUNC(__imp__sub_0005F1D0) { std::abort(); }
X86_FUNC(__imp__sub_0005EF80) { std::abort(); }
X86_FUNC(__imp__sub_0005F200) { std::abort(); }
#endif

app::Settings& app::Get() {
    static Settings settings;
    return settings;
}

bool app::Widescreen() { return false; }
float app::TargetAspect() { return 4.f / 3.f; }

static unsigned radarCalls, pulseDistance, visibilityDistance;
X86_FUNC(__imp__sub_0003B220) {
    ++radarCalls;
    pulseDistance += X86_MEM8(0x33C469);
    visibilityDistance += X86_MEM8(0x33C468);
}

constexpr float consoleStep = 1.f / 30;
static unsigned calls;
static unsigned ticks;
static double seconds;

X86_FUNC(__imp__sub_00054040) {
    ++calls;
    const bool intermediate = BetweenWorldTicks(ctx, base);
    ticks += !intermediate;
    seconds += X86_MEMF32(kStep);

    ctx.eax = 33333;
    X86_MEM32(ctx.esp + 12) = 0x81E1B;
    WorldTimerQuantum(ctx, base);
    assert(ctx.eax == (intermediate ? 0u : 33333u));
    ctx.eax = 33333;
    X86_MEM32(ctx.esp + 12) = 0x143C72;
    WorldTimerQuantum(ctx, base);
    assert(ctx.eax == 33333);
}

// Reuse one guest timer slot to exercise allocation and recycling.
X86_FUNC(__imp__sub_00081B80) {
    assert(X86_MEM32(ctx.esp + 4) == 0);
    ctx.eax = 5;
}

X86_FUNC(__imp__sub_000376F0) {
    assert(X86_MEMF32(kStep) == consoleStep);
}

X86_FUNC(__imp__sub_0007A280) {
    if (X86_MEM8(0x38B91C) & 1) {
        assert(X86_MEMF32(kStep) == consoleStep * world.tickFraction);
    } else {
        X86_MEM8(0x38B918) = uint8_t(std::round(600.f * X86_MEMF32(kStep)));
        X86_MEM8(0x38B91C) |= 1;
    }
}

static float eventStep;
X86_FUNC(__imp__sub_0016A820) {
    eventStep = X86_MEMF32(kStep);
    ctx.eax = 0x200;
    ctx.esi = 0x300;
    X86_MEMF32(ctx.eax + 4) = 2.f;
    X86_MEMF32(ctx.esi + 0x19C) = 0.04f;
    X86_MEMF32(ctx.esp) = 0.04f;
    ctx.xmm[1].f[0] = 2.04f;
    ObjectAnimationStep(ctx, base);
    ObjectAnimationEndTest(ctx, base);
    assert(ctx.xmm[1].f[0] == 2.f + X86_MEMF32(ctx.esp));
}

int main() {
    for (float factor : {1.f, 4.f / 3.f, 1.75f}) {
        for (auto edge : {hud::Anchor::Left, hud::Anchor::Center, hud::Anchor::Right}) {
            float x = hud::screenX(590.f, factor, edge);
            float host = (x - 320.f) * factor + 320.f;
            assert(std::abs(host - 590.f - hud::promptOffset(factor, edge)) < 0.001f);
        }
        assert(std::abs((640.f - hud::screenX(590.f, factor, hud::Anchor::Right)) * factor - 50.f) < 0.001f);
        float target = 320.f + 120.f / factor;
        assert(std::abs((hud::sightX(target + 12.f, target, factor) - 320.f) * factor - 132.f) < 0.001f);
    }

    static uint8_t ram[0x3A0000];
    auto* base = ram;
    X86Context ctx{};
    ctx.ecx = 0x100;
    X86_MEMF32(kStep) = consoleStep;
    X86_MEM32(ctx.ecx) = 0x2E8CD8;
    sub_00054040(ctx, base);
    assert(seconds == consoleStep && ticks == 1);

    X86_MEM32(ctx.ecx) = kWorldState;
    for (unsigned cap : {30u, 60u, 120u}) {
        calls = ticks = 0;
        seconds = 0;
        app::Get().fps_cap = cap;
        world = {};
        X86_MEMF32(ctx.esp) = 0.02f;
        MenuMaterialStep(ctx, base);
        assert(X86_MEMF32(ctx.esp) == 0.02f * (30.f / cap));
        X86_MEMF32(0x2E43B4) = 0.1f;
        ctx.xmm[0].f[0] = 0;
        PulseUp(ctx, base);
        ctx.xmm[0].f[0] += 0.1f;
        assert(std::abs(ctx.xmm[0].f[0] - 3.f / cap) < 1e-6f);
        PulseDown(ctx, base);
        assert(std::abs(ctx.xmm[0].f[0] - 0.1f) < 1e-6f);
        X86_MEM8(0x32FFD8) = 1;
        X86_MEM32(0x394BC8) = 7;
        X86_MEM32(0x394BA0) = 8; // paused
        sub_0016A820(ctx, base);
        assert(eventStep == consoleStep && !world.previousCap);
        X86_MEM32(0x394BA0) = 7;
        sub_0016A820(ctx, base);
        assert(eventStep == 1.f / cap && X86_MEMF32(kStep) == consoleStep);
        assert(X86_MEMF32(ctx.esp) == 0.04f * (30.f / cap));
        const auto phase = world.phase;
        sub_00054040(ctx, base);
        assert(world.phase == phase);
        assert(calls == 1 && ticks == (cap == 30) && seconds == 1.f / cap);
        assert(X86_MEMF32(kStep) == consoleStep && !world.betweenTicks && world.tickFraction == 1);

        X86_MEM32(ctx.esp) = 0x89F8F;
        X86_MEM32(ctx.esp + 4) = 1;
        sub_00081B80(ctx, base);
        ctx.edi = ctx.eax;
        X86_MEM32(ctx.esp + 12) = 0x81E1B;
        world.tickFraction = 30.f / cap;
        world.betweenTicks = true;
        unsigned elapsed = 0;
        for (unsigned pass = 0; pass < cap / 30; ++pass) {
            ctx.eax = 33333;
            WorldTimerQuantum(ctx, base);
            elapsed += ctx.eax;
            assert(elapsed == (pass + 1) * 33333 / (cap / 30));
        }
        X86_MEM32(ctx.esp) = 0;
        sub_00081B80(ctx, base);
        ctx.eax = 33333;
        WorldTimerQuantum(ctx, base);
        assert(ctx.eax == 0);
        world.betweenTicks = false;

        WorldClock clock;
        const auto start = WorldClock::Clock::time_point{} + std::chrono::seconds(1);
        unsigned count = 0;
        double total = 0;
        double degrees = 0;
        X86_MEMF32(0x2E615C) = 0.01f;
        double particleTravel = 0;
        unsigned particleAge = 0;
        for (unsigned frame = 1; frame <= cap * 8; ++frame) {
            const auto time = start + std::chrono::nanoseconds(1000000000LL * frame / cap);
            const float dt = clock.Advance(consoleStep, frame, cap, time);
            total += dt;
            world.tickFraction = dt / consoleStep;
            X86_MEMF32(ctx.esp + 8) = 6.f;
            PickupRotation(ctx, base);
            assert(X86_MEMF32(ctx.esp + 8) == 180.f / cap);
            degrees += X86_MEMF32(ctx.esp + 8);
            world.betweenTicks = clock.betweenTicks;
            ctx.xmm[0].f[0] = X86_MEMF32(0x2E615C);
            ParticleMotionStep(ctx, base);
            assert(ctx.xmm[0].f[0] > 0);
            particleTravel += ctx.xmm[0].f[0];
            if (!ParticleVelocityTick(ctx, base)) {
                ++particleAge;
                assert(ctx.xmm[0].f[0] == 0.01f);
            }
            count += !clock.betweenTicks;
        }
        assert(particleAge == 240 && std::abs(particleTravel - 2.4) < 1e-6);
        assert(degrees == 8 * 180);
        assert(count == 240 && std::abs(total - 8) < 1e-6);
        assert(clock.Advance(consoleStep, cap * 8 + 1, cap, start + std::chrono::seconds(12)) == 1.f / cap);
    }

    // Slow readbacks used to reset phase on every render, freezing ABPeriodic.
    for (unsigned cap : {30u, 60u, 120u}) {
        WorldClock slow;
        unsigned events = 0;
        for (unsigned i = 1; i <= cap; ++i) {
            const auto time = WorldClock::Clock::time_point{} + std::chrono::milliseconds(90 * i);
            assert(slow.Advance(consoleStep, i, cap, time) == 1.f / cap);
            events += !slow.betweenTicks;
        }
        assert(events == 30);
    }

    // A looping animation advancing 1.65 seconds through a 16/30 second
    // clip presents only 0.05 seconds of net motion per console tick.
    ctx.eax = 0x300;
    X86_MEM32(ctx.eax) = 0x400;
    const float duration = X86_MEMF32(0x40C) = 16.f / 30;
    for (unsigned passes : {1u, 2u, 4u}) {
        world.tickFraction = 1.f / passes;
        X86_MEMF32(kStep) = consoleStep / passes;
        X86_MEMF32(ctx.esi + 0x30) = 0.2f;
        ctx.xmm[0].f[0] = 0.2f / X86_MEMF32(kStep);
        PeriodicInterval(ctx, base);
        assert(int(ctx.xmm[0].f[0]) == 6);
        X86_MEMF32(kStep) = consoleStep;
        X86_MEM32(ctx.esi + 0x3C) = 0x900;
        X86_MEM8(0x9F4) = 27;
        float weight = 0, distance = 0;
        for (unsigned i = 0; i < 8 * passes; ++i) {
            ctx.xmm[0].f[0] = 1.f / 8;
            FrameStep0(ctx, base);
            weight += ctx.xmm[0].f[0];
            world.phase = double((i + 1) % passes) / passes;
            world.betweenTicks = world.phase != 0;
            for (unsigned direction : {1u, 2u}) {
                X86_MEM8(ctx.esi + 0xDC) = direction;
                ctx.xmm[1].f[0] = direction == 1 ? 81.f : 19.f;
                EmitterBrightness(ctx, base);
                const float advance = 19.f * float(world.phase);
                assert(ctx.xmm[1].f[0] == (direction == 1 ? 81 + advance : 19 - advance));
            }
            X87_ST(0) = i / passes;
            RotationPhase(ctx, base);
            assert(X87_ST(0) == double(i) / passes);
            X86_MEMF32(0x32B128) = 0.03f;
            X86_MEMF32(ctx.esi + 0x14) = 0.5f;
            ctx.xmm[0].f[0] = 0.5f - 0.03f;
            ReverseClumpTime(ctx, base);
            assert(ctx.xmm[0].f[0] == 0.5f - 0.03f / passes);
            ctx.edx = std::bit_cast<uint32_t>(-2.f);
            FrameStepEdx(ctx, base);
            distance += std::bit_cast<float>(ctx.edx);
            assert((weight >= 1) == (i + 1 == 8 * passes));
        }
        assert(weight == 1 && distance == -16);
        ctx.xmm[2].f[0] = consoleStep / passes;
        BlendLead2(ctx, base);
        assert(ctx.xmm[2].f[0] == consoleStep);
        float residual = 1;
        X86_MEMF32(0x2E5E8C) = 0.3f;
        X86_MEMF32(ctx.esi + 0x3C4) = 0;
        for (unsigned i = 0; i < passes; ++i) {
            ctx.xmm[0].f[0] = residual * 0.5f;
            PoseGain0(ctx, base);
            residual -= ctx.xmm[0].f[0];
            ctx.xmm[0].f[0] = X86_MEMF32(ctx.esi + 0x3C4) + 0.3f;
            BlendThirty(ctx, base);
            X86_MEMF32(ctx.esi + 0x3C4) = ctx.xmm[0].f[0];
        }
        assert(std::abs(residual - 0.5f) < 1e-6f);
        assert(std::abs(X86_MEMF32(ctx.esi + 0x3C4) - 0.3f) < 1e-6f);
        float sum = 0;
        for (unsigned i = 1; i <= passes; ++i) {
            world.betweenTicks = i != passes;
            X86_MEMF32(ctx.esp) = 1.65f;
            LoopAnimationStep(ctx, base);
            sum += X86_MEMF32(ctx.esp);
            assert(std::abs(std::fmod(sum, duration) - 0.05f * i / passes) < 1e-6f);
        }
        assert(std::abs(sum - 1.65f) < 1e-6f);
    }

    // Change the cap with a partly consumed tick and residual pacing error.
    // The following dispatch must begin a fresh interval at the new rate.
    WorldClock live;
    auto now = WorldClock::Clock::time_point{} + std::chrono::seconds(1);
    unsigned iteration = 0;
    for (unsigned cap : {120u, 30u, 60u, 120u, 60u, 30u}) {
        now += std::chrono::milliseconds(23);
        assert(live.Advance(consoleStep, ++iteration, cap, now) == 1.f / cap);
        assert(live.error == 0 && live.betweenTicks == (cap != 30));
        assert(live.phase == (cap == 30 ? 0.0 : 30.0 / cap));
        for (unsigned i = 1; i < cap / 30; ++i) {
            now += std::chrono::nanoseconds(1000000000 / cap + 50000);
            assert(live.Advance(consoleStep, ++iteration, cap, now) == 1.f / cap);
        }
        assert(!live.betweenTicks && live.phase == 0);
        now += std::chrono::nanoseconds(1000000000 / cap);
        live.Advance(consoleStep, ++iteration, cap, now);
    }

    world.tickFraction = 0.25f;
    const float quarter = 1 - FollowGain(0.3f);
    assert(std::abs(quarter * quarter * quarter * quarter - 0.7f) < 1e-6f);
    world.tickFraction = 0.5f;
    ctx.xmm[0].f[0] = 0.07f;
    FrameStep0(ctx, base);
    assert(ctx.xmm[0].f[0] == 0.035f);
    const float retained = 1 - FollowGain(0.3f);
    assert(std::abs(retained * retained - 0.7f) < 1e-6f);

    // Regression tests for aiming camera, reticle damping/spread, motion blur,
    // panel transitions, map pan/smooth, and per-particle spin at 30/60/120 FPS.
    ctx.edi = 0x1000;
    ctx.esp = 0x1200;
    ctx.ebx = 0x1400;
    ctx.ecx = 0x1600;
    ctx.esi = 0x1800;
    for (unsigned cap : {30u, 60u, 120u}) {
        const unsigned passes = cap / 30u;
        world.tickFraction = 1.f / passes;

        // A held stick at the guest velocity limit turns both matrices
        // through six degrees per tick, including negative rotations.
        X86Context turn{};
        float yaw = 0, pose = 0, slowPhase = 0, fastPhase = 0;
        for (unsigned i = 0; i < cap; ++i) {
            turn.eax = turn.ecx = std::bit_cast<uint32_t>(-6.f);
            FrameStepEax(turn, base);
            FrameStepEcx(turn, base);
            yaw += std::bit_cast<float>(turn.eax);
            pose += std::bit_cast<float>(turn.ecx);
            turn.xmm[1].f[0] = 0.03f;
            FrameStep1(turn, base);
            slowPhase += turn.xmm[1].f[0];
            turn.xmm[1].f[0] = 0.15f;
            FrameStep1(turn, base);
            fastPhase += turn.xmm[1].f[0];
        }
        assert(yaw == -180 && pose == yaw);
        assert(std::abs(slowPhase - 0.9f) < 1e-5f);
        assert(std::abs(fastPhase - 4.5f) < 1e-5f);

        // Message update runs once per tick, even inside WorldPass.
        app::Get().fps_cap = cap;
        X86_MEMF32(kStep) = consoleStep / passes;
        sub_000376F0(ctx, base);
        X86_MEM8(0x38B91C) = 0;
        sub_0007A280(ctx, base);
        assert(X86_MEM8(0x38B918) == 20);
        sub_0007A280(ctx, base);
        assert(X86_MEMF32(kStep) == consoleStep / passes);
        X86_MEMF32(kStep) = consoleStep;
        X86_MEM32(ctx.esp + 4) = 0x3773E;
        ctx.xmm[0].f[0] = 0.1f;
        UiStep0(ctx, base);
        assert(ctx.xmm[0].f[0] == 0.1f);
        X86_MEMF32(ctx.ecx + 0x70) = 0.1f;
        X86_MEMF32(ctx.ecx + 0x74) = 1.f;
        ctx.xmm[0].f[0] = 0.9f;
        UiPanelFadeDown(ctx, base);
        assert(ctx.xmm[0].f[0] == 0.9f);
        X86_MEM32(ctx.esp + 4) = 0x54A85;

        radarCalls = pulseDistance = visibilityDistance = 0;
        unsigned pulses = 0;
        for (unsigned i = 0; i < cap; ++i) {
            X86_MEM32(0x34081C) = cap + i / passes;
            ++X86_MEM32(kIteration);
            pulses += !HoldMapPulse(ctx, base);
            assert(HoldMapPulse(ctx, base));
            sub_0003B220(ctx, base);
            sub_0003B220(ctx, base);
        }
        assert(pulses == 30);
        assert(radarCalls == 2 * cap);
        assert(pulseDistance == 900 && visibilityDistance == 150);

        // AimCameraExcessYaw: uncapped exponential vs capped linear.
        X86_MEMF32(ctx.edi + 0x4C) = 0.2f;
        X86_MEMF32(ctx.edi + 0x40) = 0.3f;
        float excess = 1.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X86_MEMF32(ctx.esp + 0x14) = 0.2f + excess;
            ctx.xmm[0].f[0] = 0.3f * excess;
            AimCameraExcessYaw(ctx, base);
            excess -= ctx.xmm[0].f[0];
        }
        assert(std::abs(excess - 0.7f) < 1e-5f);
        float capExcess = 4.0f, capStep = 0.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X86_MEMF32(ctx.esp + 0x14) = 0.2f + capExcess;
            ctx.xmm[0].f[0] = 0.5f;
            AimCameraExcessYaw(ctx, base);
            capStep += ctx.xmm[0].f[0];
            capExcess -= ctx.xmm[0].f[0];
        }
        assert(std::abs(capStep - 0.5f) < 1e-5f);

        // AimCameraNudge0 / AimCameraDistGain.
        float nerr = 2.0f;
        for (unsigned i = 0; i < passes; ++i) {
            ctx.xmm[0].f[0] = nerr * 0.1f;
            AimCameraNudge0(ctx, base);
            nerr -= ctx.xmm[0].f[0];
        }
        assert(std::abs(nerr - 1.8f) < 1e-5f);
        float derr = 10.0f;
        X86_MEMF32(ctx.esp + 0x58) = 0.2f;
        for (unsigned i = 0; i < passes; ++i) {
            X87_ST(0) = derr;
            if (!AimCameraDistGain(ctx, base)) X87_ST(0) *= X86_MEMF32(ctx.esp + 0x58);
            derr -= X87_ST(0);
        }
        assert(std::abs(derr - 8.0f) < 1e-5f);

        // Reticle deadzone damping (0.4f/tick) and spread factors.
        float rv = 3.0f;
        for (unsigned i = 0; i < passes; ++i) {
            ctx.xmm[5].f[0] = 0.4f * rv;
            ReticleDamp5(ctx, base);
            rv = ctx.xmm[5].f[0];
        }
        assert(std::abs(rv - 1.2f) < 1e-5f);
        float acc = 1.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X87_ST(0) = acc * 0.9f;
            SpreadDecay90(ctx, base);
            acc = float(X87_ST(0));
        }
        assert(std::abs(acc - 0.9f) < 1e-5f);
        float rec = 0.5f;
        for (unsigned i = 0; i < passes; ++i) {
            X87_ST(0) = rec * 1.02f;
            SpreadRecover102(ctx, base);
            rec = float(X87_ST(0));
        }
        assert(std::abs(rec - 0.51f) < 1e-5f);
        float d9757 = 1.0f, d9554 = 1.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X87_ST(0) = d9757 * 0.9757f;
            SpreadDecay9757(ctx, base);
            d9757 = float(X87_ST(0));
            X87_ST(0) = d9554 * 0.9554f;
            SpreadDecay9554(ctx, base);
            d9554 = float(X87_ST(0));
        }
        assert(std::abs(d9757 - 0.9757f) < 1e-5f);
        assert(std::abs(d9554 - 0.9554f) < 1e-5f);

        // Motion-blur / feedback filter & CamTransitionStep.
        // Advance kIteration by 2 per step so UpdateUiClock resets deterministically
        // to target = 1/cap without sleeping against steady_clock::now().
        app::Get().fps_cap = cap;
        X86_MEM32(kIteration) = 1000 * cap; // fresh UI clock sequence
        float mb = 0.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X86_MEM32(kIteration) += 2;
            X87_ST(0) = 100.0f * 0.1f;
            MotionBlurTarget(ctx, base);
            const double t = X87_ST(0);
            X87_ST(0) = mb * 0.9f;
            MotionBlurRetain(ctx, base);
            mb = float(t + X87_ST(0));
        }
        assert(std::abs(mb - 10.0f) < 1e-3f);
        X86_MEMF32(ctx.ebx + 0x1C) = 0.0f;
        X86_MEMF32(0x2E5B20) = 0.2f;
        for (unsigned i = 0; i < passes; ++i) {
            ctx.xmm[0].f[0] = X86_MEMF32(ctx.ebx + 0x1C) + 0.2f;
            CamTransitionStep(ctx, base);
            X86_MEMF32(ctx.ebx + 0x1C) = ctx.xmm[0].f[0];
        }
        assert(std::abs(X86_MEMF32(ctx.ebx + 0x1C) - 0.2f) < 1e-5f);

        // UiPanelFadeDown & MapPanAddX.
        X86_MEMF32(ctx.ecx + 0x70) = 0.1f;
        X86_MEMF32(ctx.ecx + 0x74) = 1.0f;
        X86_MEMF32(0x2E4C90) = 400.0f;
        X86_MEMF32(ctx.esi + 0x5C4) = 0.0f;
        for (unsigned i = 0; i < passes; ++i) {
            X86_MEM32(kIteration) += 2;
            ctx.xmm[0].f[0] = X86_MEMF32(ctx.ecx + 0x74) - 0.1f;
            UiPanelFadeDown(ctx, base);
            X86_MEMF32(ctx.ecx + 0x74) = ctx.xmm[0].f[0];
            ctx.xmm[0].f[0] = X86_MEMF32(ctx.esi + 0x5C4) + 400.0f;
            MapPanAddX(ctx, base);
            X86_MEMF32(ctx.esi + 0x5C4) = ctx.xmm[0].f[0];
        }
        assert(std::abs(X86_MEMF32(ctx.ecx + 0x74) - 0.9f) < 1e-5f);
        assert(std::abs(X86_MEMF32(ctx.esi + 0x5C4) - 400.0f) < 1e-3f);
    }

    // AimTurnAngleEax / AimTurnAngleEcx: controller scales by tickFraction,
    // mouse free-aim supplies exact angle without double timestep scaling.
    world.tickFraction = 0.25f;
    g_mouse_turn.Reset();
    ctx.eax = std::bit_cast<uint32_t>(-6.0f);
    ctx.ecx = std::bit_cast<uint32_t>(4.0f);
    AimTurnAngleEax(ctx, base);
    AimTurnAngleEcx(ctx, base);
    assert(std::abs(std::bit_cast<float>(ctx.eax) - (-1.5f)) < 1e-5f);
    assert(std::abs(std::bit_cast<float>(ctx.ecx) - 1.0f) < 1e-5f);

    g_mouse_turn.active = true;
    g_mouse_turn.angle_deg = -12.5f;
    ctx.eax = std::bit_cast<uint32_t>(-1.8f);
    ctx.ecx = std::bit_cast<uint32_t>(-1.8f);
    AimTurnAngleEax(ctx, base);
    AimTurnAngleEcx(ctx, base);
    assert(std::abs(std::bit_cast<float>(ctx.eax) - (-12.5f)) < 1e-5f);
    assert(std::abs(std::bit_cast<float>(ctx.ecx) - (-12.5f)) < 1e-5f);
    g_mouse_turn.angle_deg = 0.0f;
    ctx.ecx = std::bit_cast<uint32_t>(-1.8f);
    AimTurnAngleEcx(ctx, base);
    assert(std::bit_cast<float>(ctx.ecx) == 0.0f);
    g_mouse_turn.Reset();
    world.tickFraction = 1.0f;
}
