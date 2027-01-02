#pragma once
// Which of the renderer's colour images the clear a resolve asks for is made
// in.
//
// EDRAM is one memory: a tile holds 32 bits a sample whatever the title
// declares the surface over it to be, and a resolve's clear (RB_COPY_CONTROL
// bit 8) writes RB_COLOR_CLEAR into the samples it read. The renderer keeps
// an image for each way a tile has been declared (renderer_state.h,
// TargetKey: base tile, pitch, samples, scale and the host's format), so a
// clear made through one declaration reaches the others' images only if it
// is made in them as well; left alone they hold what was last drawn through
// them, which on the console the clear had wiped.
//
// A frame can rely on that: depth is drawn into a 32_FLOAT surface and
// resolved with a clear to FFFFFFFF, and something is then blended (the
// destination times one minus the source) into the same tiles declared
// 8_8_8_8, with no clear of their own -- the white the resolve left is the
// blend's "nothing". Without the rule the 8_8_8_8 image there still holds
// the frame before's finished picture, and whatever is resolved from those
// tiles is that picture times what was blended.
//
// The rule alone, with no device in it (tests/tile_clear_test.cpp);
// ClearAfterResolve (renderer_targets.cpp) applies it where the title says
// so (T_RESOLVE_CLEARS_TILES in title.h, or MW2_RESOLVE_CLEARS_TILES).
#include <cstdint>

namespace vk::tile_clear
{
    // A colour surface as its image is keyed.
    struct Surface
    {
        uint32_t baseTile = 0, pitch = 0, samples = 0, scale = 0;
        uint32_t format = 0;    // the host's
    };

    // The same samples of EDRAM under two declarations: they begin at one
    // tile and are as wide, as many times sampled and drawn at one scale. A
    // surface of another pitch at the same base tile lays its rows over
    // other tiles, and what part of it a clear's rectangle is has not been
    // worked out here: it is left as it was.
    constexpr bool SameTiles(const Surface& a, const Surface& b)
    {
        return a.baseTile == b.baseTile && a.pitch == b.pitch && a.samples == b.samples && a.scale == b.scale;
    }

    // Whether the clear of `cleared` is made in `other`'s image too. Not in
    // an image of its own format, which is the one the resolve read and has
    // cleared already, and only in one whose samples are the 32 bits as
    // RB_COLOR_CLEAR holds them (`takes32Bits`: the 8_8_8_8 family, which
    // ClearColour writes).
    constexpr bool Reaches(const Surface& cleared, const Surface& other, bool takes32Bits)
    {
        return takes32Bits && other.format != cleared.format && SameTiles(cleared, other);
    }
}
