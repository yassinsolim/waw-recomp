// Which colour images a resolve's clear is made in
// (runtime/gpu/vulkan/tile_clear.h): the image of another format on the same
// tiles, so that a frame which clears a surface through one declaration and
// blends into the same tiles through another finds the clear there, and not
// the frame before's picture.
#include "tile_clear.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    using namespace vk::tile_clear;

    // The host formats' numbers do not matter to the rule, only that they
    // differ.
    constexpr uint32_t kRgba8 = 37, kFloat32 = 100, kRgba16f = 97;

    // The renderer's images as the rule sees them: one for each declaration,
    // each holding one value over all of it.
    struct Image
    {
        Surface surface;
        uint32_t holds = 0;
    };

    struct Renderer
    {
        bool rule = false;
        std::vector<Image> images;

        Image& Of(const Surface& surface)
        {
            for (Image& image : images)
                if (SameTiles(image.surface, surface) && image.surface.format == surface.format) return image;
            images.push_back({ surface, 0 });
            return images.back();
        }
        // A resolve of `surface` that clears colour to `packed`.
        void ResolveAndClear(const Surface& surface, uint32_t packed)
        {
            Of(surface).holds = packed;
            if (!rule) return;
            for (Image& other : images)
                if (Reaches(surface, other.surface, other.surface.format == kRgba8)) other.holds = packed;
        }
    };

    // A frame of the kind the header describes, twice over: depth into a
    // 32_FLOAT surface at tile 608 resolved with a clear to white, the shadows
    // blended into the same tiles as 8_8_8_8, that resolved with a clear to
    // the scene's background, the scene drawn. What the 8_8_8_8 image holds
    // when the second frame's shadows are blended into it.
    uint32_t ShadowsBlendedInto(bool rule)
    {
        constexpr uint32_t kWhite = 0xFFFFFFFFu, kBackground = 0xFFBFBFCCu, kPicture = 0x00123456u;
        const Surface depth{ 608, 1280, 0, 1, kFloat32 }, colour{ 608, 1280, 0, 1, kRgba8 };
        Renderer renderer;
        renderer.rule = rule;
        uint32_t found = 0;
        for (int frame = 0; frame < 2; frame++)
        {
            renderer.Of(colour);                            // the image is there from the first frame on
            renderer.ResolveAndClear(depth, kWhite);
            found = renderer.Of(colour).holds;              // the shadows blend into this
            renderer.ResolveAndClear(colour, kBackground);
            renderer.Of(colour).holds = kPicture;           // the scene and all that is drawn over it
        }
        return found;
    }
}

int main()
{
    const Surface cleared{ 608, 1280, 0, 1, kFloat32 };

    Check(Reaches(cleared, { 608, 1280, 0, 1, kRgba8 }, true),
          "the 8_8_8_8 image on the same tiles is cleared with the 32_FLOAT surface");
    Check(!Reaches(cleared, { 608, 1280, 0, 1, kFloat32 }, false) && !Reaches(cleared, cleared, true),
          "the image of the surface's own format is the resolve's own: not cleared a second time");
    Check(!Reaches(cleared, { 608, 1280, 0, 1, kRgba16f }, false),
          "an image whose samples are not the 32 bits of the clear is left as it was");
    Check(!Reaches(cleared, { 0, 1280, 0, 1, kRgba8 }, true), "another base tile is another surface");
    Check(!Reaches(cleared, { 608, 640, 0, 1, kRgba8 }, true), "another pitch lays its rows over other tiles");
    Check(!Reaches(cleared, { 608, 1280, 1, 1, kRgba8 }, true), "another sample count is other samples");
    Check(!Reaches(cleared, { 608, 1280, 0, 2, kRgba8 }, true), "an image drawn at another scale is another pass's");
    // Either way round: the 8_8_8_8 surface's clear reaches nothing of the
    // float image (its samples are not those 32 bits), which the title clears
    // by a draw of its own.
    Check(!Reaches({ 608, 1280, 0, 1, kRgba8 }, cleared, false),
          "a clear through 8_8_8_8 is not made in the float image");

    Check(ShadowsBlendedInto(true) == 0xFFFFFFFFu,
          "with the rule the shadows are blended into the white the depth surface's resolve left");
    Check(ShadowsBlendedInto(false) == 0x00123456u,
          "without it they are blended into the frame before's picture (what the rule is for)");

    if (g_failures)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("tile-clear: all checks passed\n");
    return 0;
}
