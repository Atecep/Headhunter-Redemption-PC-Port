#pragma once

#include "core/log.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace typography {

// Fragment-shader specialization flags stored in gpu::TexInfo::flags.
// Native guest texture data, vertex positions, glyph advances, UVs, colors,
// transparency, blend state, and 4:3 widescreen composition stay untouched.
enum : uint8_t {
    FontMask = 1,   // High-contrast monochrome/alpha font atlas (stronger contour)
    FontColor = 2,  // Multi-channel / soft-shadow / outlined font atlas (gentler contour)
};

struct RegisteredFont {
    uint32_t data = 0;       // Guest virtual address of level-0 texture data
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0;
    uint8_t flags = 0;
    bool linear = false;
    char id[24]{};
};

// Small fixed registry populated from Font::DrawChar (0x35C48) whenever a
// RenderWare font texture is first encountered. Read lock-free or under a
// lightweight mutex on the draw path.
inline constexpr size_t kMaxFonts = 32;

inline std::mutex& RegistryMutex() {
    static std::mutex m;
    return m;
}
inline std::array<RegisteredFont, kMaxFonts>& Registry() {
    static std::array<RegisteredFont, kMaxFonts> reg{};
    return reg;
}
inline std::atomic<size_t>& RegistryCount() {
    static std::atomic<size_t> n{0};
    return n;
}
inline std::atomic<uint32_t>& LastFontRaster() {
    static std::atomic<uint32_t> r{0};
    return r;
}
inline std::atomic<uint32_t>& LastFontHeader() {
    static std::atomic<uint32_t> h{0};
    return h;
}
inline std::atomic<uint8_t>& LastFontKind() {
    static std::atomic<uint8_t> k{0};
    return k;
}

inline bool TraceEnabled() {
    static const bool enabled = std::getenv("HH_FONT_TRACE") != nullptr;
    return enabled;
}

inline bool Disabled() {
    static const bool disabled = std::getenv("HH_ORIGINAL_FONTS") != nullptr;
    return disabled;
}

inline uint8_t KindForFormat(uint32_t format) {
    // Pure alpha/luminance masks (A8, LIN_A8, L8, LIN_L8) can use a stronger
    // contour slope; RGBA/DXT/P8 atlases often carry outlines or soft shadows.
    switch (format) {
    case 0x00: // L8
    case 0x13: // LIN_L8
    case 0x19: // A8
    case 0x1F: // LIN_A8
        return FontMask;
    default:
        return FontColor;
    }
}

inline uint32_t ReadGuest32(const uint8_t* base, uint32_t addr) {
    uint32_t v = 0;
    if (base && addr >= 0x1000 && addr < 0x03FF0000) {
        std::memcpy(&v, base + addr, sizeof(v));
    }
    return v;
}

// Find the Xbox IDirect3DTexture8 header embedded inside or pointed to by an
// RwRaster (RenderWare 3.6 Xbox). Scans the small raster extension block once
// per unseen raster and caches the resolved texture backing address.
inline bool ResolveRasterTexture(const uint8_t* base, uint32_t raster, uint32_t& outHeader) {
    if (!base || !raster) return false;
    // Check common RenderWare 3.6 Xbox raster extension offsets (pointer to D3D8 texture).
    static constexpr uint32_t kCandidateOffsets[] = {
        0x24, 0x28, 0x2C, 0x30, 0x34, 0x38, 0x3C, 0x40, 0x44, 0x48, 0x4C, 0x50,
    };
    for (uint32_t off : kCandidateOffsets) {
        const uint32_t ptr = ReadGuest32(base, raster + off);
        if (ptr < 0x10000 || ptr >= 0x04000000) continue;
        const uint32_t common = ReadGuest32(base, ptr);
        if ((common & 0x70000u) == 0x40000u) { // D3DCOMMON_TYPE_TEXTURE
            gpu::TextureDesc desc;
            if (gpu::Describe(ptr, desc) && desc.data && desc.width >= 32 && desc.height >= 32) {
                outHeader = ptr;
                return true;
            }
        }
    }
    return false;
}

// Called from DrawFontGlyph (0x35C48) with the active Font* (ctx.edi).
inline void NoteFontDraw(const char* fontId, uint32_t fontObj, const uint8_t* base) {
    if (!fontObj || !base || Disabled()) return;
    const uint32_t rwTex = ReadGuest32(base, fontObj + 0x14);
    if (!rwTex) return;
    const uint32_t raster = ReadGuest32(base, rwTex);
    if (!raster) return;

    // Fast path: same raster as the previous glyph.
    if (raster == LastFontRaster().load(std::memory_order_relaxed)) return;

    uint32_t d3dHeader = 0;
    const bool resolved = ResolveRasterTexture(base, raster, d3dHeader);
    LastFontRaster().store(raster, std::memory_order_relaxed);
    if (!resolved) {
        if (TraceEnabled()) {
            const uint32_t w = ReadGuest32(base, raster + 0x0C);
            const uint32_t h = ReadGuest32(base, raster + 0x10);
            LOGW("font_trace: failed to resolve D3D8 header for id=%s raster=0x%08X (%ux%u)",
                 fontId ? fontId : "?", raster, w, h);
        }
        return;
    }

    gpu::TextureDesc desc;
    if (!gpu::Describe(d3dHeader, desc) || !desc.data) return;

    const uint8_t kind = KindForFormat(desc.format);
    LastFontHeader().store(d3dHeader, std::memory_order_relaxed);
    LastFontKind().store(kind, std::memory_order_relaxed);

    // Register backing address once.
    const size_t current = RegistryCount().load(std::memory_order_acquire);
    auto& reg = Registry();
    for (size_t i = 0; i < current; ++i) {
        if (reg[i].data == desc.data && reg[i].width == desc.width && reg[i].height == desc.height) {
            return;
        }
    }

    std::lock_guard lock(RegistryMutex());
    const size_t count = RegistryCount().load(std::memory_order_relaxed);
    for (size_t i = 0; i < count; ++i) {
        if (reg[i].data == desc.data && reg[i].width == desc.width && reg[i].height == desc.height) {
            return;
        }
    }
    if (count < kMaxFonts) {
        RegisteredFont entry{};
        entry.data = desc.data;
        entry.width = desc.width;
        entry.height = desc.height;
        entry.format = desc.format;
        entry.flags = kind;
        entry.linear = desc.linear;
        if (fontId) std::strncpy(entry.id, fontId, sizeof(entry.id) - 1);
        reg[count] = entry;
        RegistryCount().store(count + 1, std::memory_order_release);
        if (TraceEnabled()) {
            const uint32_t cellH = ReadGuest32(base, fontObj + 0xED8);
            LOGR("font_trace: registered id=%s data=0x%08X hdr=0x%08X %ux%u fmt=0x%02X lin=%d lv=%u cellH=%u kind=%u",
                 entry.id, entry.data, d3dHeader, entry.width, entry.height,
                 entry.format, int(entry.linear), desc.levels, cellH, unsigned(kind));
        }
    }
}

inline uint8_t Classify(const gpu::State& s, int stage, const gpu::TextureDesc& d) {
    if (Disabled() || stage != 0 || s.ps || d.levels != 1 || !d.data) return 0;
    const size_t count = RegistryCount().load(std::memory_order_acquire);
    if (!count) return 0;
    const auto& reg = Registry();
    for (size_t i = 0; i < count; ++i) {
        if (reg[i].data == d.data && reg[i].width == d.width &&
            reg[i].height == d.height && reg[i].format == d.format) {
            if (TraceEnabled()) {
                static int hits = 0;
                if (hits < 20) {
                    ++hits;
                    LOGR("font_trace: classify hit id=%s data=0x%08X vs=0x%X kind=%u",
                         reg[i].id, d.data, s.vs_handle, unsigned(reg[i].flags));
                }
            }
            return reg[i].flags;
        }
    }
    return 0;
}

// Reconstruct glyph contours via a 4x4 Catmull-Rom field and analytic
// derivatives (adapted from Crimson Sea PC Port Phase 2.8.12 / ebaf8f7).
// Works in premultiplied RGB so transparent texels cannot bleed color, and
// fades smoothly to the native sample when footprint >= 1.0 (minification).
inline std::string Reconstruct(const gpu::TexInfo& tex, int stage) {
    const unsigned kind = tex.flags & ~gpu::kTexWide;
    if (stage != 0 || (kind != FontMask && kind != FontColor)) return {};

    std::string code = "{\nfloat2 pos = tc0.xy / tc0.w;\n";
    if (!tex.rect) code += "pos *= texsize[0].xy;\n";
    code += kind == FontMask ? "float strength = 0.88;\n" : "float strength = 0.78;\n";
    code += R"(
    float2 pt = pos - 0.5;
    float2 f = frac(pt);
    float2 g = 1 - f;
    float2 w0 = -0.5*f*g*g;
    float2 w3 = -0.5*g*f*f;
    float2 w1 = g - 2*w0 + w3;
    float2 w2 = f - 2*w3 + w0;
    float4 wx = float4(w0.x,w1.x,w2.x,w3.x);
    float4 wy = float4(w0.y,w1.y,w2.y,w3.y);
    int2 origin = int2(floor(pt));
    int2 lo = int2(0,0), hi = int2(texsize[0].xy)-1;
    float4 field = 0;
    // Analytic derivatives of the Catmull-Rom basis give a continuous normal
    // across GPU fragment quad boundaries (unlike coarse ddx/ddy on alpha).
    float2 d0 = 0.5*g*(3*f-1);
    float2 d3 = 0.5*f*(3*f-2);
    float2 d1 = -1-2*d0+d3;
    float2 d2 = 1-2*d3+d0;
    float4 dx = float4(d0.x,d1.x,d2.x,d3.x);
    float4 dy = float4(d0.y,d1.y,d2.y,d3.y);
    float2 slope = 0;
    float4 lower = 1, upper = 0;
    [unroll] for (int j=0; j<4; ++j) {
        [unroll] for (int k=0; k<4; ++k) {
            int2 q = clamp(origin + int2(k-1,j-1),lo,hi);
            float4 ink = tex0.Load(int3(q,0));
            field += float4(ink.rgb*ink.a,ink.a) * wx[k] * wy[j];
            slope += ink.a * float2(dx[k]*wy[j],wx[k]*dy[j]);
            if (j>=1 && j<=2 && k>=1 && k<=2) {
                lower = min(lower,ink);
                upper = max(upper,ink);
            }
        }
    }
    float alpha = clamp(field.a,lower.a,upper.a);
    float3 rgb = clamp(field.rgb / max(field.a,0.0001),lower.rgb,upper.rgb);
    float2 grad = float2(dot(slope,ddx(pos)),dot(slope,ddy(pos)));
    float pixelWidth = max(length(grad),0.0001);
    float distancePx = (alpha-0.5) / pixelWidth;
    float coverage = saturate(0.5 + distancePx);
    float footprint = max(length(ddx(pos)),length(ddy(pos)));
    float contrast = smoothstep(0.22,0.64,length(slope));
    float magnification = 1-smoothstep(0.35,1.0,footprint);
    if (footprint < 1.0) {
        t0 = float4(rgb,lerp(alpha,coverage,contrast*magnification*strength));
    }
}
)";
    return code;
}

}  // namespace typography
