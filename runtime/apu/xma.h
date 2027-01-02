#pragma once
#include <cstdint>
#if defined(MW2_KERNEL_XMA)
#include <initializer_list>
#include <utility>
#endif

// The console's XMA decoder: 320 hardware contexts, each a 64-byte block in
// physical memory the title fills in directly, driven by a register window at
// 0x7FEA0000. The title's XAudio2 (statically linked, so already recompiled)
// allocates contexts through XMACreateContext, points them at 2 KB XMA2 packets
// and a small PCM ring, and kicks them by writing a bit into the window; the
// decoder writes 16-bit big-endian PCM into the ring and advances the context's
// bit offset, and XAudio2 reads the ring on its next pass.
//
// Decoding is done on the kicking thread, so by the time the store returns the
// context already reflects the work -- the closest thing to the hardware's
// latency that costs nothing to reason about.
namespace apu::xma
{
    void Initialise();

    // The guest address of a free context (in the physical arena, as the title
    // turns it back into a physical address by masking), or 0 when all are taken.
    uint32_t AllocateContext();
    void     ReleaseContext(uint32_t guestAddress);

    // A store into the register window. `value` is the register's content as
    // the little-endian hardware holds it.
    void RegisterStore(uint32_t address, uint32_t value);

    void Report();

#if defined(MW2_KERNEL_XMA)
    // The kernel's XMA calls (kernel/xma_kernel.cpp), for a sound library
    // that does not fill a context in or write the registers itself: it
    // asks the kernel for every field and for the decoder's start and stop.
    // A context is named by its guest address, as AllocateContext gave it;
    // false (or 0) for an address that is none.
    enum class Field : uint32_t
    {
        // A buffer is kept by the guest address the title gave, not by its
        // physical address as the hardware has it: the console's two windows
        // onto its memory are two memories here, and a physical address does
        // not say which was meant. The title cannot tell: it never reads one.
        Input0, Input0Packets, Input0Valid,
        Input1, Input1Packets, Input1Valid,
        InputReadOffset,                      // in bits, from the current buffer's start
        Output, OutputBlocks, OutputValid,    // the PCM ring, in blocks of 256 bytes
        OutputReadOffset, OutputWriteOffset,  // in blocks
        SubframeDecodeCount, Stereo, SampleRate,
        LoopStart, LoopEnd, LoopCount, LoopSubframeEnd, LoopSubframeSkip,
        PacketMetadata,
    };
    using Fields = std::initializer_list<std::pair<Field, uint32_t>>;

    // A context for a new stream: the block cleared, the decoder with it,
    // then these fields.
    bool Restart(uint32_t context, Fields fields);
    // Fields changed, the rest as they were. Both wait out a decode in flight.
    bool Set(uint32_t context, Fields fields);
    uint32_t Get(uint32_t context, Field field);
    // Decodes now, on the calling thread, until the input is spent or the
    // ring is full: what a kick of the context's register bit does.
    bool Enable(uint32_t context);
    // Waits for a decode of the context in flight on another thread to end;
    // with `wait` false, says whether there is none and does not wait.
    bool Block(uint32_t context, bool wait);
#endif
}
