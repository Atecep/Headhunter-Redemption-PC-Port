#pragma once

namespace hud {
enum class Anchor { Center, Left, Right };
inline thread_local Anchor anchor = Anchor::Center;

// Map guest pixels onto a full-width 640-unit viewport, keeping the
// authored distance to the chosen edge in units of screen height.
constexpr float screenX(float x, float expansion, Anchor edge) {
    const float pivot = edge == Anchor::Left ? 0.f : edge == Anchor::Right ? 640.f : 320.f;
    return pivot + (x - pivot) / expansion;
}

constexpr float sightX(float x, float center, float expansion) {
    return center + (x - center) / expansion;
}

constexpr float promptOffset(float expansion, Anchor edge) {
    return (edge == Anchor::Left ? -320.f : edge == Anchor::Right ? 320.f : 0.f) * (expansion - 1.f);
}
}
