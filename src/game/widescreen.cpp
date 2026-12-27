#include "app/app.h"
#include "hud_layout.h"

#include "cpu/x86_ops.h"
#include "gpu/texture.h"
#include "xdk/d3d8.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

X86_EXTERN_FUNC(sub_002969B0);

namespace {
// RenderWare camera and raster layout (verified from sub_001DC710, sub_001DCB70,
// sub_001DF010 and sub_001DF130).
constexpr uint32_t kCameraManagerPtr = 0x38BF00;
constexpr uint32_t kCameraManagerMain = 0x18;
constexpr uint32_t kSkinnedCameraPtr = 0x3AF320;
constexpr uint32_t kCameraProjection = 0x14;
constexpr uint32_t kCameraFrameBuffer = 0x60;
constexpr uint32_t kCameraViewWindowX = 0x68;
constexpr uint32_t kCameraRecipViewWindowX = 0x70;

constexpr uint32_t kRasterWidth = 0x0C;
constexpr uint32_t kRasterHeight = 0x10;
constexpr uint32_t kRasterType = 0x20;

constexpr uint32_t kRwPerspective = 1;
constexpr uint32_t kRwParallel = 2;
constexpr uint8_t kRwRasterCameraTexture = 5;

// Guest raster dimensions (NTSC 640x480).
constexpr float kGuestWidth = 640.0f;
constexpr float kGuestHeight = 480.0f;

// Explicit scope counter for genuine fullscreen guest overlays (letterbox bars,
// fades and flashes). Avoids vertex-width heuristics inside RwIm2D draws so HUD,
// menu art and subtitles keep their original positioning.
thread_local int g_fullscreenOverlay = 0;

template <auto Original>
void FullscreenOverlay(X86Context& ctx, uint8_t* base) {
    ++g_fullscreenOverlay;
    Original(ctx, base);
    --g_fullscreenOverlay;
}

// Matches app::kGame.host_aspect exactly: Hor+ for the active widescreen or
// ultrawide aspect (16:9, 21:9, or Auto monitor aspect), 1.0 (4:3) otherwise.
float Expansion() {
    return app::Widescreen() ? app::TargetAspect() / (4.0f / 3.0f) : 1.0f;
}

bool IsMainPerspectiveCamera(uint32_t camera, uint8_t* base) {
    if (!camera || X86_MEM32(camera + kCameraProjection) != kRwPerspective) return false;
    const uint32_t manager = X86_MEM32(kCameraManagerPtr);
    if (manager && camera == X86_MEM32(manager + kCameraManagerMain)) return true;
    const uint32_t raster = X86_MEM32(camera + kCameraFrameBuffer);
    if (!raster) return false;
    if ((X86_MEM8(raster + kRasterType) & 0x07) == kRwRasterCameraTexture) return false;
    return X86_MEM32(raster + kRasterWidth) == uint32_t(kGuestWidth) &&
           X86_MEM32(raster + kRasterHeight) == uint32_t(kGuestHeight);
}

bool IsMainRenderTarget() {
    uint32_t w = 0, h = 0;
    const auto& s = d3d::State();
    gpu::SurfaceSize(s.rt.header ? s.rt : s.zs, w, h);
    return w == uint32_t(kGuestWidth) && h == uint32_t(kGuestHeight);
}

template <auto Original>
void WithHorPlusCamera(X86Context& ctx, uint8_t* base, uint32_t camera) {
    const float factor = Expansion();
    if (factor == 1.0f || !IsMainPerspectiveCamera(camera, base)) {
        Original(ctx, base);
        return;
    }
    const float vwX = X86_MEMF32(camera + kCameraViewWindowX);
    const float rvwX = X86_MEMF32(camera + kCameraRecipViewWindowX);
    // Preserve viewWindow.y (vertical FOV) while widening viewWindow.x = tan(hFOV/2).
    // Restoring immediately prevents double-scaling across sync/begin-update calls
    // and keeps runtime 16:9 <-> 4:3 switches exact.
    X86_MEMF32(camera + kCameraViewWindowX) = vwX * factor;
    X86_MEMF32(camera + kCameraRecipViewWindowX) = rvwX / factor;
    Original(ctx, base);
    X86_MEMF32(camera + kCameraViewWindowX) = vwX;
    X86_MEMF32(camera + kCameraRecipViewWindowX) = rvwX;
}

// A parallel camera can draw ordinary meshes, including a subraster
// with its own clipping rectangle. Use the same edge transform for both
// endpoints of the guest viewport. D3D updates projection and clipping.
void BindViewport(X86Context ctx, uint8_t* base, const gpu::Viewport& viewport) {
    // Use a private call frame below the guest stack for SetViewport.
    const auto caller = X86_MEM32(ctx.esp);
    ctx.esp -= sizeof(viewport);
    std::memcpy(base + ctx.esp, &viewport, sizeof(viewport));
    X86_PUSH32(ctx.esp);
    X86_PUSH32(caller);
    sub_002969B0(ctx, base);
}

void BindHudViewport(X86Context& ctx, uint8_t* base) {
    auto viewport = d3d::State().viewport;
    const auto x = [&](uint32_t pixel) {
        return uint32_t(std::lround(hud::screenX(float(pixel), Expansion(), hud::anchor)));
    };
    const uint32_t right = x(viewport.x + viewport.w);
    viewport.x = x(viewport.x);
    viewport.w = right - viewport.x;
    BindViewport(ctx, base, viewport);
    d3d::ExchangeDrawHorizontalScale(1.f);
}

template<auto Original, hud::Anchor Edge, bool mesh = false>
void DrawHud(X86Context& ctx, uint8_t* base) {
    if (Expansion() == 1 || !IsMainRenderTarget()) {
        Original(ctx, base);
        return;
    }
    const auto saved = hud::anchor;
    hud::anchor = Edge;
    const auto viewport = d3d::State().viewport;
    float previous = 1.f;
    if constexpr (mesh) {
        previous = d3d::ExchangeDrawHorizontalScale(1.f);
        BindHudViewport(ctx, base);
    }
    Original(ctx, base);
    if constexpr (mesh) {
        BindViewport(ctx, base, viewport);
        d3d::ExchangeDrawHorizontalScale(previous);
    }
    hud::anchor = saved;
}

template <auto Original>
void DrawIm2D(X86Context& ctx, uint8_t* base) {
    const float factor = Expansion();
    if (factor == 1.0f || !IsMainRenderTarget()) {
        Original(ctx, base);
        return;
    }
    const auto ret = X86_MEM32(ctx.esp);
    const bool peripheral = !g_fullscreenOverlay && hud::anchor != hud::Anchor::Center;
    // The combat sight projects through camera+0x20, already widened.
    // The ring, cross and lock marker have separate local geometry.
    const bool sight = ret == 0x8138A || ret == 0x813AE || ret == 0x813EB;
    const bool screen = d3d::ExchangeGuestScreenSpace(true);
    const float previous = d3d::ExchangeDrawHorizontalScale(
        g_fullscreenOverlay || peripheral || sight ? 1.f : 1.f / factor);
    const uint32_t verts = X86_MEM32(ctx.esp + 8);
    const uint32_t count = X86_MEM32(ctx.esp + 12);
    // RenderWare adds the viewport origin to local Im2D coordinates.
    // The radar subraster and mesh panels already contain the edge shift.
    const auto edge = d3d::State().viewport.x ? hud::Anchor::Left : hud::anchor;
    const uint32_t n = (peripheral || sight) && verts ? count : 0;
    std::array<float, 24> local;
    std::vector<float> larger;
    if (n > local.size()) larger.resize(n);
    float* original = larger.empty() ? local.data() : larger.data();
    // Ring and cross use the animated aim point (local +0x2C), lock
    // uses the projected target (+0x40). Account for outstanding pushes.
    const auto offset = ret == 0x813EB ? 0x60 : ret == 0x813AE ? 0x3C : 0x4C;
    const float center = sight ? X86_MEMF32(ctx.esp + offset) : 0.f;
    for (uint32_t i = 0; i < n; ++i) {
        float& x = X86_MEMF32(verts + 28 * i);
        original[i] = x;
        x = sight ? hud::sightX(x, center, factor) : hud::screenX(x, factor, edge);
    }
    Original(ctx, base);
    for (uint32_t i = 0; i < n; ++i)
        X86_MEMF32(verts + 28 * i) = original[i];
    d3d::ExchangeDrawHorizontalScale(previous);
    d3d::ExchangeGuestScreenSpace(screen);
}
}  // namespace

// Parallel cameras also draw the interface through ordinary RenderWare meshes.
// Begin/end update bind and clear the single current camera at 0x3AF320.
X86_EXTERN_FUNC(__imp__sub_001DC790);
X86_FUNC(sub_001DC790) {
    const uint32_t camera = X86_MEM32(ctx.esp + 4);
    __imp__sub_001DC790(ctx, base);
    if (ctx.eax && app::Widescreen() && X86_MEM32(camera + kCameraProjection) == kRwParallel &&
        IsMainRenderTarget()) {
        d3d::ExchangeGuestScreenSpace(true);
        d3d::ExchangeDrawHorizontalScale(1.f / Expansion());
        if (hud::anchor != hud::Anchor::Center) BindHudViewport(ctx, base);
    }
}

X86_EXTERN_FUNC(__imp__sub_001DC760);
X86_FUNC(sub_001DC760) {
    __imp__sub_001DC760(ctx, base);
    d3d::ExchangeGuestScreenSpace(false);
    d3d::ExchangeDrawHorizontalScale(1.f);
}

// RwCameraSync(RwCamera* camera)
X86_EXTERN_FUNC(__imp__sub_001DC710);
X86_FUNC(sub_001DC710) {
    WithHorPlusCamera<__imp__sub_001DC710>(ctx, base, X86_MEM32(ctx.esp + 4));
}

// RwCameraBeginUpdate(RwCamera* camera) [arg2 at esp+8]
X86_EXTERN_FUNC(__imp__sub_001DF130);
X86_FUNC(sub_001DF130) {
    WithHorPlusCamera<__imp__sub_001DF130>(ctx, base, X86_MEM32(ctx.esp + 8));
}

// Programmable skinned-geometry setup: builds the separate projection matrix
// at 0x3983D0 from [0x3AF320]+0x70 (recipViewWindow.x) after RwCameraBeginUpdate
// has already restored the camera fields.
X86_EXTERN_FUNC(__imp__sub_0017A3B0);
X86_FUNC(sub_0017A3B0) {
    WithHorPlusCamera<__imp__sub_0017A3B0>(ctx, base, X86_MEM32(kSkinnedCameraPtr));
}

// RenderWare Xbox vertex-shader pipeline setup: builds the projection matrix at
// 0x3A4AF0 from [0x3AF320]+0x70 (recipViewWindow.x) after RwCameraBeginUpdate
// has already restored the camera fields.
X86_EXTERN_FUNC(__imp__sub_0022B8E0);
X86_FUNC(sub_0022B8E0) {
    WithHorPlusCamera<__imp__sub_0022B8E0>(ctx, base, X86_MEM32(kSkinnedCameraPtr));
}

// Explicit fullscreen overlays (no vertex-width heuristics):
// - sub_0008F360: cinematic letterbox bars
// - sub_0008C6F0: fullscreen fade
// - sub_00090380: fullscreen flash / tint
X86_EXTERN_FUNC(__imp__sub_0008F360);
X86_FUNC(sub_0008F360) { FullscreenOverlay<__imp__sub_0008F360>(ctx, base); }

X86_EXTERN_FUNC(__imp__sub_0008C6F0);
X86_FUNC(sub_0008C6F0) { FullscreenOverlay<__imp__sub_0008C6F0>(ctx, base); }

X86_EXTERN_FUNC(__imp__sub_00090380);
X86_FUNC(sub_00090380) { FullscreenOverlay<__imp__sub_00090380>(ctx, base); }

// The pause screen draws its dimmer and moving scan band before the
// menu artwork. These same rectangle helpers also draw individual widgets.
X86_EXTERN_FUNC(__imp__sub_0003C9D0);
X86_FUNC(sub_0003C9D0) {
    if (X86_MEM32(ctx.esp) == 0x57780)
        FullscreenOverlay<__imp__sub_0003C9D0>(ctx, base);
    else
        __imp__sub_0003C9D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0003CF80);
X86_FUNC(sub_0003CF80) {
    if (X86_MEM32(ctx.esp) == 0x577EC)
        FullscreenOverlay<__imp__sub_0003CF80>(ctx, base);
    else
        __imp__sub_0003CF80(ctx, base);
}

// Both IRIS activation branches use the noise layer at HUD + 0x5DC.
// The same renderer also draws a separate inset at HUD + 0x600.
X86_EXTERN_FUNC(__imp__sub_00037280);
X86_FUNC(sub_00037280) {
    const uint32_t ret = X86_MEM32(ctx.esp);
    if (ret == 0x3A54F || ret == 0x3A5CA)
        FullscreenOverlay<__imp__sub_00037280>(ctx, base);
    else
        __imp__sub_00037280(ctx, base);
}

// XDK D3DDevice_GetViewportOffsetAndScale(float* offset, float* scale):
// 3D programmable-shader pipelines (0x17A3B0 and 0x22DED3->0x22B8E0) read the
// guest device's 640x480 viewport scale/offset (320, 320) while VulkanBackend
// renders to the widened surf.x = 640 * factor. Widen scale.x and shift
// offset.x to the widened horizontal centre so programmable 3D geometry aligns
// with fixed-function geometry (0x333A08).
X86_EXTERN_FUNC(__imp__sub_002935A0);
X86_FUNC(sub_002935A0) {
    const uint32_t ret = X86_MEM32(ctx.esp);
    const uint32_t outOffset = X86_MEM32(ctx.esp + 4);
    const uint32_t outScale = X86_MEM32(ctx.esp + 8);
    __imp__sub_002935A0(ctx, base);
    const float factor = Expansion();
    if (factor != 1.0f && IsMainRenderTarget() && (ret == 0x17A3CBu || ret == 0x22DEE7u)) {
        const float halfW = X86_MEMF32(outScale);
        X86_MEMF32(outOffset) += halfW * (factor - 1.0f);
        X86_MEMF32(outScale) = halfW * factor;
    }
}

// RwIm2DRenderPrimitive(RwPrimitiveType prim, RwIm2DVertex* verts, RwInt32 numVerts)
X86_EXTERN_FUNC(__imp__sub_001EC4C0);
X86_FUNC(sub_001EC4C0) { DrawIm2D<__imp__sub_001EC4C0>(ctx, base); }

// RwIm2DRenderIndexedPrimitive(RwPrimitiveType prim, RwIm2DVertex* verts, RwInt32 numVerts, ...)
X86_EXTERN_FUNC(__imp__sub_001EC700);
X86_FUNC(sub_001EC700) { DrawIm2D<__imp__sub_001EC700>(ctx, base); }

// Instruction hook at 0x467B1 (sub_000463F0): before D3DDevice_DrawVerticesUP
// composites the bloom pass onto the main backbuffer.
void ExpandBloomQuad(X86Context& ctx, uint8_t* base) {
    const float factor = Expansion();
    if (factor == 1.0f || !IsMainRenderTarget()) return;
    const uint32_t vertices = X86_MEM32(ctx.esp + 8);
    const uint32_t count = X86_MEM32(ctx.esp + 4);
    const uint32_t stride = X86_MEM32(ctx.esp + 12);
    if (!vertices || count != 4 || stride != 32) return;
    float minX = X86_MEMF32(vertices);
    float maxX = minX;
    for (uint32_t i = 1; i < 4; ++i) {
        const float x = X86_MEMF32(vertices + i * 32);
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
    }
    if (minX > 0.0f || maxX < kGuestWidth - 1.0f) return;
    // Fixed-function pretransformed (FVF 0x204) draws are centred by surf.w = size.dx
    // in the shader epilogue, so expand around the horizontal midpoint to cover
    // the full widened 16:9 target (host 0..1280) with zero seam on either side.
    const float center = (minX + maxX) * 0.5f;
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t addr = vertices + i * 32;
        const float x = X86_MEMF32(addr);
        X86_MEMF32(addr) = center + (x - center) * factor;
    }
}

#define HUD_GROUP(address, edge, mesh) \
    X86_EXTERN_FUNC(__imp__sub_##address); \
    X86_FUNC(sub_##address) { DrawHud<__imp__sub_##address, hud::Anchor::edge, mesh>(ctx, base); }

// Radar opens its own parallel cameras. Weapon/status meshes share
// the current HUD camera. The four left panels draw from 0x39EE9..39EFE.
HUD_GROUP(00038B90, Right, false)
HUD_GROUP(00039560, Right, true)
HUD_GROUP(00037F20, Left, false)
HUD_GROUP(000383E0, Left, false)
HUD_GROUP(000385D0, Left, false)
HUD_GROUP(00038810, Left, false)
#undef HUD_GROUP

// The target readout below the radar has a separate camera in 0x7F960.
X86_EXTERN_FUNC(__imp__sub_00075D80);
X86_FUNC(sub_00075D80) {
    if (X86_MEM32(ctx.esp) == 0x81443) hud::anchor = hud::Anchor::Right;
    __imp__sub_00075D80(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00075DB0);
X86_FUNC(sub_00075DB0) {
    if (X86_MEM32(ctx.esp) == 0x81ABE) hud::anchor = hud::Anchor::Center;
    __imp__sub_00075DB0(ctx, base);
}
