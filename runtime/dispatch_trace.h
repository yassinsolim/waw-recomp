#pragma once
// Black Ops III's own LZO1X decoder on a stream of every instruction, before
// the title starts: MW2_ENGINE_LOG=1 in a diagnostics build, and nothing in
// any other (dispatch_trace.cpp).
#include <cstdint>

struct PPCContext;

namespace dispatch_trace
{
    void BeforeStart(PPCContext& ctx, uint8_t* base);
}
