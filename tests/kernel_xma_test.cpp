// The kernel's XMA calls (runtime/kernel/xma_kernel.cpp)
// against a stand-in for the decoder: what each call reads of its arguments,
// which fields of a context it reads and writes, and what it answers.
// Synthetic memory only; the decoder itself (FFmpeg) is not in the test.
#include "tests/fake_guest.h"
#include "runtime/apu/xma.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <map>

PPC_FUNC(__imp__XMAInitializeContext);
PPC_FUNC(__imp__XMASetLoopData);
PPC_FUNC(__imp__XMASetInputBuffer0);
PPC_FUNC(__imp__XMASetInputBuffer1);
PPC_FUNC(__imp__XMAIsInputBuffer0Valid);
PPC_FUNC(__imp__XMAIsInputBuffer1Valid);
PPC_FUNC(__imp__XMASetInputBuffer0Valid);
PPC_FUNC(__imp__XMASetInputBuffer1Valid);
PPC_FUNC(__imp__XMAGetInputBufferReadOffset);
PPC_FUNC(__imp__XMASetInputBufferReadOffset);
PPC_FUNC(__imp__XMAIsOutputBufferValid);
PPC_FUNC(__imp__XMASetOutputBufferValid);
PPC_FUNC(__imp__XMAGetOutputBufferReadOffset);
PPC_FUNC(__imp__XMAGetOutputBufferWriteOffset);
PPC_FUNC(__imp__XMASetOutputBufferReadOffset);
PPC_FUNC(__imp__XMAGetPacketMetadata);
PPC_FUNC(__imp__XMAEnableContext);
PPC_FUNC(__imp__XMADisableContext);
PPC_FUNC(__imp__XMABlockWhileInUse);

using apu::xma::Field;

namespace
{
    constexpr uint32_t kContext = 0x00900040, kOther = 0x00900080, kNoContext = 0x00123456;
    constexpr uint32_t kInvalidArgument = 0x80070057;

    // A context as the stand-in keeps it: the fields by name, and what was
    // asked of the decoder.
    struct Fake
    {
        std::map<Field, uint32_t> fields;
        bool busy = false;      // another thread is in a decode
        int restarts = 0, enables = 0, waits = 0, looks = 0;
    };
    std::map<uint32_t, Fake> g_contexts;

    Fake* Find(uint32_t context)
    {
        const auto it = g_contexts.find(context);
        return it == g_contexts.end() ? nullptr : &it->second;
    }
}

namespace apu::xma
{
    bool Restart(uint32_t context, Fields fields)
    {
        Fake* fake = Find(context);
        if (!fake) return false;
        fake->fields.clear();
        fake->restarts++;
        for (const auto& [field, value] : fields) fake->fields[field] = value;
        return true;
    }

    bool Set(uint32_t context, Fields fields)
    {
        Fake* fake = Find(context);
        if (!fake) return false;
        for (const auto& [field, value] : fields) fake->fields[field] = value;
        return true;
    }

    uint32_t Get(uint32_t context, Field field)
    {
        Fake* fake = Find(context);
        if (!fake) return 0;
        const auto it = fake->fields.find(field);
        return it == fake->fields.end() ? 0 : it->second;
    }

    bool Enable(uint32_t context)
    {
        Fake* fake = Find(context);
        if (!fake) return false;
        fake->enables++;
        return true;
    }

    bool Block(uint32_t context, bool wait)
    {
        Fake* fake = Find(context);
        if (!fake) return false;
        if (wait) { fake->waits++; return true; }
        fake->looks++;
        return !fake->busy;
    }
}

int main()
{
    uint8_t* base = guest::Base();
    Fake& fake = g_contexts[kContext];
    g_contexts[kOther].fields[Field::LoopCount] = 77;   // another context, which no call below names

    const auto call = [&](PPCFunc* function, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0)
    {
        PPCContext ctx{};
        ctx.r3.u64 = a0; ctx.r4.u64 = a1; ctx.r5.u64 = a2;
        // What a caller leaves in the registers' top halves is not an argument.
        ctx.r3.u64 |= 0xDEADBEEF00000000ull; ctx.r4.u64 |= 0xDEADBEEF00000000ull;
        function(ctx, base);
        return ctx.r3.u32;
    };

    // XMA_CONTEXT_INIT, byte for byte as the console has it: the second
    // stream of a looping stereo sound at 44.1 kHz, sixteen packets in the
    // first buffer and no second buffer.
    constexpr uint32_t init = 0x2000;
    const uint8_t initBytes[56] = {
        0x85, 0x12, 0x30, 0x00,     // input buffer 0
        0x00, 0x00, 0x00, 0x10,     // its packets
        0x00, 0x00, 0x00, 0x00,     // input buffer 1: none
        0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x40, 0x20,     // read offset: past the header of packet 1
        0xA0, 0x34, 0x56, 0x00,     // output ring
        0x00, 0x00, 0x00, 0x1E,     // its blocks
        0x85, 0x20, 0x00, 0x00,     // work buffer, not taken
        0x00, 0x00, 0x00, 0x02,     // subframes a pass
        0x00, 0x00, 0x00, 0x01,     // one channel beyond the first
        0x00, 0x00, 0x00, 0x02,     // rate: up to 44.1 kHz
        0x00, 0x01, 0x23, 0x45,     // loop start
        0x00, 0x0A, 0xBC, 0xDE,     // loop end
        0xFF, 0x03, 0x01, 0x00,     // loop count (for ever), subframe end, subframe skip
    };
    std::memcpy(base + init, initBytes, sizeof initBytes);
    fake.fields[Field::OutputValid] = 1;                // left by the stream before: a new stream starts clear
    assert(call(__imp__XMAInitializeContext, kContext, init) == X_STATUS_SUCCESS);
    const std::map<Field, uint32_t> expected = {
        { Field::Input0, 0x85123000u }, { Field::Input0Packets, 16 }, { Field::Input1, 0 }, { Field::Input1Packets, 0 },
        { Field::InputReadOffset, 0x4020 }, { Field::Output, 0xA0345600u }, { Field::OutputBlocks, 30 },
        { Field::SubframeDecodeCount, 2 }, { Field::Stereo, 1 }, { Field::SampleRate, 2 },
        { Field::LoopStart, 0x12345 }, { Field::LoopEnd, 0xABCDE }, { Field::LoopCount, 255 },
        { Field::LoopSubframeEnd, 3 }, { Field::LoopSubframeSkip, 1 },
    };
    assert(fake.fields == expected);
    assert(fake.restarts == 1);
    // One channel is no channel beyond the first; any more is stereo.
    for (const auto [beyond, stereo] : { std::pair{ 0u, 0u }, std::pair{ 1u, 1u }, std::pair{ 5u, 1u } })
    {
        *GuestPtr<be32>(init + 36) = beyond;
        assert(call(__imp__XMAInitializeContext, kContext, init) == X_STATUS_SUCCESS);
        assert(fake.fields.at(Field::Stereo) == stereo);
    }
    assert(fake.restarts == 4);
    // No structure is no stream.
    assert(call(__imp__XMAInitializeContext, kContext, 0) == kInvalidArgument);
    assert(fake.restarts == 4);

    // The buffers' flags, which the title sets and the decoder clears.
    assert(call(__imp__XMAIsInputBuffer0Valid, kContext) == 0);
    assert(call(__imp__XMAIsInputBuffer1Valid, kContext) == 0);
    assert(call(__imp__XMAIsOutputBufferValid, kContext) == 0);
    assert(call(__imp__XMASetInputBuffer0Valid, kContext) == X_STATUS_SUCCESS);
    assert(call(__imp__XMAIsInputBuffer0Valid, kContext) == 1);
    assert(call(__imp__XMAIsInputBuffer1Valid, kContext) == 0);
    assert(call(__imp__XMASetInputBuffer1Valid, kContext) == X_STATUS_SUCCESS);
    assert(call(__imp__XMAIsInputBuffer1Valid, kContext) == 1);
    assert(call(__imp__XMASetOutputBufferValid, kContext) == X_STATUS_SUCCESS);
    assert(call(__imp__XMAIsOutputBufferValid, kContext) == 1);
    fake.fields[Field::Input0Valid] = 0;                // the decoder has read the first buffer
    assert(call(__imp__XMAIsInputBuffer0Valid, kContext) == 0);
    assert(call(__imp__XMAIsInputBuffer1Valid, kContext) == 1);

    // A buffer and its packets, the other buffer left alone.
    assert(call(__imp__XMASetInputBuffer1, kContext, 0x85140000u, 8) == X_STATUS_SUCCESS);
    assert(fake.fields.at(Field::Input1) == 0x85140000u && fake.fields.at(Field::Input1Packets) == 8);
    assert(fake.fields.at(Field::Input0) == 0x85123000u && fake.fields.at(Field::Input0Packets) == 16);
    assert(call(__imp__XMASetInputBuffer0, kContext, 0xA0400000u, 3) == X_STATUS_SUCCESS);
    assert(fake.fields.at(Field::Input0) == 0xA0400000u && fake.fields.at(Field::Input0Packets) == 3);
    assert(fake.fields.at(Field::Input1) == 0x85140000u && fake.fields.at(Field::Input1Packets) == 8);

    // The offsets.
    assert(call(__imp__XMAGetInputBufferReadOffset, kContext) == 0x4020);
    assert(call(__imp__XMASetInputBufferReadOffset, kContext, 0x8020) == X_STATUS_SUCCESS);
    assert(call(__imp__XMAGetInputBufferReadOffset, kContext) == 0x8020);
    assert(call(__imp__XMAGetOutputBufferReadOffset, kContext) == 0);
    assert(call(__imp__XMASetOutputBufferReadOffset, kContext, 7) == X_STATUS_SUCCESS);
    assert(call(__imp__XMAGetOutputBufferReadOffset, kContext) == 7);
    fake.fields[Field::OutputWriteOffset] = 9;          // the decoder has written two blocks more
    assert(call(__imp__XMAGetOutputBufferWriteOffset, kContext) == 9);
    assert(call(__imp__XMAGetOutputBufferReadOffset, kContext) == 7);
    fake.fields[Field::PacketMetadata] = 5;
    assert(call(__imp__XMAGetPacketMetadata, kContext) == 5);

    // XMA_LOOP_DATA alone: the loop's five fields and no other.
    constexpr uint32_t loop = 0x2100;
    const uint8_t loopBytes[12] = { 0x00, 0x00, 0x08, 0x20, 0x00, 0x02, 0x00, 0x40, 0x02, 0x00, 0x07, 0x00 };
    std::memcpy(base + loop, loopBytes, sizeof loopBytes);
    const std::map<Field, uint32_t> before = fake.fields;
    assert(call(__imp__XMASetLoopData, kContext, loop) == X_STATUS_SUCCESS);
    std::map<Field, uint32_t> looped = before;
    looped[Field::LoopStart] = 0x820; looped[Field::LoopEnd] = 0x20040; looped[Field::LoopCount] = 2;
    looped[Field::LoopSubframeEnd] = 0; looped[Field::LoopSubframeSkip] = 7;
    assert(fake.fields == looped);
    assert(call(__imp__XMASetLoopData, kContext, 0) == kInvalidArgument);
    assert(fake.fields == looped);

    // The decoder's start, and the title's leave to change a context.
    assert(call(__imp__XMAEnableContext, kContext) == X_STATUS_SUCCESS);
    assert(fake.enables == 1);
    assert(call(__imp__XMADisableContext, kContext, 1) == X_STATUS_SUCCESS);
    assert(fake.waits == 1 && fake.looks == 0);
    assert(call(__imp__XMADisableContext, kContext, 0) == X_STATUS_SUCCESS);
    assert(fake.waits == 1 && fake.looks == 1);
    fake.busy = true;
    assert(call(__imp__XMADisableContext, kContext, 0) == 1);          // not yet, and no wait
    assert(fake.waits == 1 && fake.looks == 2);
    assert(call(__imp__XMADisableContext, kContext, 1) == X_STATUS_SUCCESS);
    assert(call(__imp__XMABlockWhileInUse, kContext) == X_STATUS_SUCCESS);
    assert(fake.waits == 3 && fake.looks == 2);
    assert(fake.enables == 1 && fake.restarts == 4);
    assert(fake.fields == looped);

    // An address that is no context: refused, nothing read as a field, and
    // no context touched.
    const Fake untouched = fake;
    for (PPCFunc* setter : { __imp__XMAInitializeContext, __imp__XMASetLoopData, __imp__XMASetInputBuffer0,
                             __imp__XMASetInputBuffer1, __imp__XMASetInputBuffer0Valid, __imp__XMASetInputBuffer1Valid,
                             __imp__XMASetInputBufferReadOffset, __imp__XMASetOutputBufferValid,
                             __imp__XMASetOutputBufferReadOffset, __imp__XMAEnableContext, __imp__XMABlockWhileInUse })
        assert(call(setter, kNoContext, init, 4) == kInvalidArgument);
    for (PPCFunc* getter : { __imp__XMAIsInputBuffer0Valid, __imp__XMAIsInputBuffer1Valid, __imp__XMAIsOutputBufferValid,
                             __imp__XMAGetInputBufferReadOffset, __imp__XMAGetOutputBufferReadOffset,
                             __imp__XMAGetOutputBufferWriteOffset, __imp__XMAGetPacketMetadata })
        assert(call(getter, kNoContext) == 0);
    assert(call(__imp__XMADisableContext, kNoContext, 1) == 1);
    assert(fake.fields == untouched.fields && fake.restarts == untouched.restarts && fake.enables == untouched.enables &&
           fake.waits == untouched.waits && fake.looks == untouched.looks);
    const Fake& other = g_contexts[kOther];
    assert(other.fields.size() == 1 && other.fields.at(Field::LoopCount) == 77);
    assert(other.restarts == 0 && other.enables == 0 && other.waits == 0 && other.looks == 0);
    return 0;
}
