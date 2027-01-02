// The kernel's XMA calls. A sound library linked into a title (XAudio2)
// fills a decoder context in itself and starts it through the hardware's
// registers (apu/xma.cpp); a library that does not asks the kernel for every
// field of the context, for the decoder's start and for its stop, and the
// context is the same block of the same decoder. XMACreateContext and
// XMAReleaseContext, which every title has, are in audio.cpp.
//
// Nothing of this file is compiled unless MW2_KERNEL_XMA is on
// (CMakeLists.txt).
#if defined(MW2_KERNEL_XMA)
#include <ppc_recomp_shared.h>
#include "kernel.h"
#include "../guest.h"
#include "../log.h"
#include "../apu/xma.h"
#include <atomic>

using apu::xma::Field;

namespace
{
    constexpr uint32_t X_E_FALSE      = 0x00000001;   // S_FALSE: done, and the answer is no
    constexpr uint32_t X_E_INVALIDARG = 0x80070057;

    // XMA_CONTEXT_INIT, what XMAInitializeContext is given: eleven words and
    // the loop.
    enum : uint32_t
    {
        kInitInput0 = 0, kInitInput0Packets = 4, kInitInput1 = 8, kInitInput1Packets = 12,
        kInitInputReadOffset = 16, kInitOutput = 20, kInitOutputBlocks = 24,
        // 28: a work buffer for the hardware, which the decoder here has no use for
        kInitSubframeDecodeCount = 32,
        kInitChannelsBeyondOne = 36,    // 0 for one channel, 1 for two
        kInitSampleRate = 40,           // 0 to 3: up to 24, 32, 44.1 and 48 kHz
        kInitLoop = 44,
    };
    // XMA_LOOP_DATA, there and what XMASetLoopData is given.
    enum : uint32_t { kLoopStart = 0, kLoopEnd = 4, kLoopCount = 8, kLoopSubframeEnd = 9, kLoopSubframeSkip = 10 };

    uint32_t Word(uint32_t address) { return *GuestPtr<be32>(address); }
    uint32_t Byte(uint32_t address) { return *GuestPtr<uint8_t>(address); }

    // What a call that was given no context answers; said a few times, since
    // it is the title's sound that is then missing.
    uint32_t Refused(const char* call, uint32_t context)
    {
        static std::atomic<uint32_t> said{ 0 };
        if (said++ < 8) LOGW("xma: %s of %08X, which is not a context", call, context);
        return X_E_INVALIDARG;
    }

    // A setter's answer.
    uint32_t Done(bool known, const char* call, uint32_t context)
    {
        return known ? X_STATUS_SUCCESS : Refused(call, context);
    }
}

// (context, const XMA_CONTEXT_INIT*): the context for a new stream. Either
// input buffer may be null (the second is, where a title has the whole sound
// in one).
PPC_FUNC(__imp__XMAInitializeContext)
{
    const uint32_t context = ctx.r3.u32, init = ctx.r4.u32;
    if (!init) { ctx.r3.u64 = X_E_INVALIDARG; return; }
    const uint32_t loop = init + kInitLoop;
    ctx.r3.u64 = Done(apu::xma::Restart(context, {
        { Field::Input0, Word(init + kInitInput0) }, { Field::Input0Packets, Word(init + kInitInput0Packets) },
        { Field::Input1, Word(init + kInitInput1) }, { Field::Input1Packets, Word(init + kInitInput1Packets) },
        { Field::InputReadOffset, Word(init + kInitInputReadOffset) },
        { Field::Output, Word(init + kInitOutput) }, { Field::OutputBlocks, Word(init + kInitOutputBlocks) },
        { Field::SubframeDecodeCount, Word(init + kInitSubframeDecodeCount) },
        { Field::Stereo, Word(init + kInitChannelsBeyondOne) != 0 },
        { Field::SampleRate, Word(init + kInitSampleRate) },
        { Field::LoopStart, Word(loop + kLoopStart) }, { Field::LoopEnd, Word(loop + kLoopEnd) },
        { Field::LoopCount, Byte(loop + kLoopCount) },
        { Field::LoopSubframeEnd, Byte(loop + kLoopSubframeEnd) },
        { Field::LoopSubframeSkip, Byte(loop + kLoopSubframeSkip) },
    }), "XMAInitializeContext", context);
}

// (context, const XMA_LOOP_DATA*)
PPC_FUNC(__imp__XMASetLoopData)
{
    const uint32_t context = ctx.r3.u32, loop = ctx.r4.u32;
    if (!loop) { ctx.r3.u64 = X_E_INVALIDARG; return; }
    ctx.r3.u64 = Done(apu::xma::Set(context, {
        { Field::LoopStart, Word(loop + kLoopStart) }, { Field::LoopEnd, Word(loop + kLoopEnd) },
        { Field::LoopCount, Byte(loop + kLoopCount) },
        { Field::LoopSubframeEnd, Byte(loop + kLoopSubframeEnd) },
        { Field::LoopSubframeSkip, Byte(loop + kLoopSubframeSkip) },
    }), "XMASetLoopData", context);
}

// (context, buffer, packets): an input buffer and how many 2 KB packets it holds.
PPC_FUNC(__imp__XMASetInputBuffer0)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::Input0, ctx.r4.u32 }, { Field::Input0Packets, ctx.r5.u32 } }),
                      "XMASetInputBuffer0", ctx.r3.u32);
}

PPC_FUNC(__imp__XMASetInputBuffer1)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::Input1, ctx.r4.u32 }, { Field::Input1Packets, ctx.r5.u32 } }),
                      "XMASetInputBuffer1", ctx.r3.u32);
}

// The decoder clears a buffer's flag when it has read it to its end.
PPC_FUNC(__imp__XMAIsInputBuffer0Valid) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::Input0Valid); }
PPC_FUNC(__imp__XMAIsInputBuffer1Valid) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::Input1Valid); }

PPC_FUNC(__imp__XMASetInputBuffer0Valid)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::Input0Valid, 1 } }), "XMASetInputBuffer0Valid", ctx.r3.u32);
}

PPC_FUNC(__imp__XMASetInputBuffer1Valid)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::Input1Valid, 1 } }), "XMASetInputBuffer1Valid", ctx.r3.u32);
}

// In bits from the start of the buffer being read.
PPC_FUNC(__imp__XMAGetInputBufferReadOffset) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::InputReadOffset); }

PPC_FUNC(__imp__XMASetInputBufferReadOffset)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::InputReadOffset, ctx.r4.u32 } }),
                      "XMASetInputBufferReadOffset", ctx.r3.u32);
}

// The PCM ring. The decoder clears its flag when it has filled it, and the
// title sets it again once it has read some; both offsets are in blocks of
// 256 bytes.
PPC_FUNC(__imp__XMAIsOutputBufferValid) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::OutputValid); }

PPC_FUNC(__imp__XMASetOutputBufferValid)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::OutputValid, 1 } }), "XMASetOutputBufferValid", ctx.r3.u32);
}

PPC_FUNC(__imp__XMAGetOutputBufferReadOffset)  { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::OutputReadOffset); }
PPC_FUNC(__imp__XMAGetOutputBufferWriteOffset) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::OutputWriteOffset); }

PPC_FUNC(__imp__XMASetOutputBufferReadOffset)
{
    ctx.r3.u64 = Done(apu::xma::Set(ctx.r3.u32, { { Field::OutputReadOffset, ctx.r4.u32 } }),
                      "XMASetOutputBufferReadOffset", ctx.r3.u32);
}

PPC_FUNC(__imp__XMAGetPacketMetadata) { ctx.r3.u64 = apu::xma::Get(ctx.r3.u32, Field::PacketMetadata); }

// The hardware decodes an enabled context for as long as it has input and
// room in the ring, and the title enables it again after every buffer it
// gives and every read of the ring. Here the decoding is done in the call,
// to the same end: the input spent or the ring full when it returns.
PPC_FUNC(__imp__XMAEnableContext)
{
    ctx.r3.u64 = Done(apu::xma::Enable(ctx.r3.u32), "XMAEnableContext", ctx.r3.u32);
}

// (context, wait): the title's leave to change the context. Nothing decodes
// between two enables, so the context is at rest but for an enable another
// thread is in: waited for, or with `wait` zero answered "not yet".
PPC_FUNC(__imp__XMADisableContext)
{
    ctx.r3.u64 = apu::xma::Block(ctx.r3.u32, ctx.r4.u32 != 0) ? X_STATUS_SUCCESS : X_E_FALSE;
}

PPC_FUNC(__imp__XMABlockWhileInUse)
{
    ctx.r3.u64 = Done(apu::xma::Block(ctx.r3.u32, true), "XMABlockWhileInUse", ctx.r3.u32);
}
#endif
