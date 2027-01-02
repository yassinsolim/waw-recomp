// Three jump-table dispatches whose switch-table entry names the wrong
// register: what each call takes, and what the table has for it.
//
// The recompiler makes a `switch` of a `bctr` from the title's switch tables:
// the register that holds the index, and the cases. XenonAnalyse takes both
// from a compare it finds before the dispatch, and for these three the compare
// is of another value: the function before it bounds a team (Call of Duty
// 4's multiplayer), the function itself bounds its number of parameters
// (World at War) or tests the stream's first byte (Black Ops III). The switch
// then runs on that register, with that compare's number of cases and
// `default: return` for the rest. The entries are left as they are (mending
// one changes the title's recompiled code, which a game library is taken by:
// docs/game-library.md); the hooks here are how a run shows which case a
// call takes, with the tables as they are and with mended ones.
//
// MW2_ENGINE_LOG=1, in a diagnostics build (a release build has none of these
// hooks): a `dispatch:` line for every call, with the registers, the case
// taken, the case the table has for the index, and `right` or `WRONG`.
//
// Call of Duty 4's multiplayer, the opposing team's name (sub_822F9D88): the
// table is indexed by r4 and the entry said r3. Its one caller passes the
// team in both (the three calls of sub_822F9E68: `mr r4,r3`, `li r4,0; li
// r3,0`, `mr r3,r4`), so the two never differed and no call took a wrong
// case; and that caller is the menus' `player( otherteamname )`, which no
// menu of the disc has, so a match makes no call at all. What shows the
// dispatch is the sixteen calls made here before the title starts, every
// team with every index. The case is told by what came back and by whether
// the function asked for a team's own name on the way (cases 0 and 3 do).
//
// World at War's campaign executable, which is its co-op's and Nazi Zombies'
// too: the script's coopinfo(kind, player[, text]) (sub_821D0E70). The table
// is indexed by r31, the kind (seven of them, msgcoop_1stplace to
// msgcoop_collectible); the entry XenonAnalyse wrote said r3 with four cases,
// and stood before the right one tools/intext_switch_tables.py adds. r3 is 0
// there, what the name's compare returned, so every kind took case 0: "^ kind
// client" to every player. The kill streak's two kinds (2 and 3) are meant
// for the one player, and the two messages (4 and 5) carry a text that case 0
// never reads. The case is told by what the function sent while it ran.
//
// Black Ops III's two executables, the LZO1X decoder (sub_82616188, the
// zombies' sub_8260D120): one table of 768 cases indexed by r9, the
// instruction byte and 256 times the decoder's state (lzo1x.h); the entry
// said r8, the byte alone, with 18 cases. A byte of 18 or more returned from
// the function at once with nothing written, and one under 16 took the
// case of another state. Its one caller is the stream packs' block reader,
// for a block of kind 5 or 6, and no pack on the disc, in title update 5 or
// in the Compatibility Packs has one, so the game never calls it: the line
// for a call is there for a pack that does. What shows the dispatch is the
// stream of every instruction (lzo1x::EveryInstruction, all 768 cases), given
// to the title's decoder before the title starts, with what the format's own
// decoder makes of it beside the result.
#include <ppc_recomp_shared.h>
#include "dispatch_trace.h"
#include "title.h"
#include "diagnostics.h"
#include "guest.h"
#include "kernel/kernel.h"
#include "log.h"
#include "lzo1x.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#if MW2_DIAGNOSTICS

namespace {

[[maybe_unused]] bool Traced()
{
    static const bool traced = diag::Flag("MW2_ENGINE_LOG");
    return traced;
}

}

#if defined(T_CG_GetOpposingTeamName) && defined(T_CG_GetTeamName)

namespace {

// The table's four words, by index.
constexpr uint32_t kTeamCases[4] = { 0x822F9DBC, 0x822F9DD8, 0x822F9DF0, 0x822F9DBC };
// While the opposing team's name is looked up on this thread: how often it
// asked for a team's own name. -1 outside it.
thread_local int t_ownNames = -1;
// The call is one of BeforeStart's, not the title's.
thread_local bool t_asked = false;

}

GUEST_HOOK(T_CG_GetTeamName)
{
    if (t_ownNames >= 0) ++t_ownNames;
    GUEST_ORIG(T_CG_GetTeamName)(ctx, base);
}

GUEST_HOOK(T_CG_GetOpposingTeamName)
{
    if (!Traced()) {
        GUEST_ORIG(T_CG_GetOpposingTeamName)(ctx, base);
        return;
    }
    const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32;
    t_ownNames = 0;
    GUEST_ORIG(T_CG_GetOpposingTeamName)(ctx, base);
    const int ownNames = std::exchange(t_ownNames, -1);

    const uint32_t result = ctx.r3.u32;
    const bool text = result >= PPC_IMAGE_BASE && result < PPC_IMAGE_BASE + PPC_IMAGE_SIZE;
    const char* name = text ? reinterpret_cast<const char*>(base + result) : "";
    const char* who = t_asked ? ", asked before the title starts" : "";
    // 0 when the switch had no case for its register and returned at once:
    // r3 is then what it was, a team and no text.
    uint32_t taken = 0;
    if (ownNames > 0) taken = kTeamCases[0];
    else if (text && !std::strcmp(name, "TEAM_ALLIES")) taken = kTeamCases[1];
    else if (text && !std::strcmp(name, "TEAM_AXIS")) taken = kTeamCases[2];
    else if (text) taken = kTeamCases[0];        // "": the case's own refusal of a team over 3
    const uint32_t right = r4 < 4 ? kTeamCases[r4] : 0;
    if (taken)
        LOGI("dispatch: " GUEST_NAME(T_CG_GetOpposingTeamName) " (the opposing team's name%s): r3 %u, r4 %u: took the case at"
             " %08X (\"%s\"); r4's is %08X: %s", who, r3, r4, taken, name, right, taken == right ? "right" : "WRONG");
    else
        LOGI("dispatch: " GUEST_NAME(T_CG_GetOpposingTeamName) " (the opposing team's name%s): r3 %u, r4 %u: took no case and"
             " returned %08X; r4's is %08X: WRONG", who, r3, r4, result, right);
}

#endif

#if defined(T_Scr_CoopInfo) && defined(T_SV_GameSendServerCommand) && defined(T_Scr_GetNumParam) \
    && defined(T_Scr_GetString)

namespace {

constexpr const char* kCoopKinds[7] = {
    "msgcoop_1stplace", "msgcoop_playerdown", "msgcoop_killstreakwon", "msgcoop_killstreaklost",
    "msgcoop_message_player", "msgcoop_message_all", "msgcoop_collectible",
};
// The table's seven words, by kind: "^ kind client" to every player, "^ kind"
// to the player, "^ kind client text" to the player (4) or to every player.
constexpr uint32_t kCoopCases[7] = {
    0x821D0FF4, 0x821D0FF4, 0x821D1024, 0x821D1024, 0x821D1050, 0x821D1050, 0x821D0FF4,
};

// What coopinfo sent while it ran on this thread. Plain data: a script error
// leaves the function by longjmp, past this file's frames.
struct CoopSent
{
    bool inside;
    int count;
    int32_t client;
    char text[96];
};
thread_local CoopSent t_coop;

bool SameName(const char* a, const char* b)
{
    for (; *a && *b; ++a, ++b)
        if ((*a | 0x20) != (*b | 0x20)) return false;
    return *a == *b;
}

}

GUEST_HOOK(T_SV_GameSendServerCommand)
{
    if (t_coop.inside) {
        ++t_coop.count;
        t_coop.client = ctx.r3.s32;
        std::snprintf(t_coop.text, sizeof t_coop.text, "%s",
                      ctx.r5.u32 ? reinterpret_cast<const char*>(base + ctx.r5.u32) : "");
    }
    GUEST_ORIG(T_SV_GameSendServerCommand)(ctx, base);
}

GUEST_HOOK(T_Scr_CoopInfo)
{
    if (!Traced()) {
        GUEST_ORIG(T_Scr_CoopInfo)(ctx, base);
        return;
    }
    // The kind's name, asked for as the function asks for it, when the call
    // has the two or three parameters the function goes on with.
    char kind[40] = "";
    {
        const PPCContext saved = ctx;
        ctx.r3.u64 = 0;
        GUEST_FUNC(T_Scr_GetNumParam)(ctx, base);
        if (ctx.r3.u32 >= 2 && ctx.r3.u32 <= 3) {
            ctx.r3.u64 = 0;
            ctx.r4.u64 = 0;
            GUEST_FUNC(T_Scr_GetString)(ctx, base);
            if (ctx.r3.u32) std::snprintf(kind, sizeof kind, "%s", reinterpret_cast<const char*>(base + ctx.r3.u32));
        }
        ctx = saved;
    }
    int index = -1;
    for (int i = 0; i < 7 && index < 0; ++i)
        if (SameName(kind, kCoopKinds[i])) index = i;

    t_coop = CoopSent{ true, 0, 0, "" };
    GUEST_ORIG(T_Scr_CoopInfo)(ctx, base);
    t_coop.inside = false;
    if (index < 0) {
        LOGI("dispatch: " GUEST_NAME(T_Scr_CoopInfo) " (coopinfo \"%s\"): not one of the seven kinds, no dispatch", kind);
        return;
    }
    // "^ kind client" has three words, "^ kind" two, "^ kind client text" four or more.
    int words = 0;
    for (const char* at = t_coop.text; *at;) {
        while (*at == ' ') ++at;
        if (*at) ++words;
        while (*at && *at != ' ') ++at;
    }
    const uint32_t taken = t_coop.count == 0 ? 0 : words == 3 ? kCoopCases[0] : words == 2 ? kCoopCases[2] : kCoopCases[4];
    const uint32_t right = kCoopCases[index];
    char to[24] = "every player";
    if (t_coop.client != -1) std::snprintf(to, sizeof to, "client %d", t_coop.client);
    if (taken)
        LOGI("dispatch: " GUEST_NAME(T_Scr_CoopInfo) " (coopinfo \"%s\"): r31 %d: took the case at %08X (sent \"%s\" to %s);"
             " r31's is %08X: %s", kind, index, taken, t_coop.text, to, right, taken == right ? "right" : "WRONG");
    else
        LOGI("dispatch: " GUEST_NAME(T_Scr_CoopInfo) " (coopinfo \"%s\"): r31 %d: sent nothing (the function refused its"
             " parameters, or the switch had no case for its register); r31's case is %08X", kind, index, right);
}

#endif

#ifdef T_LZO1X_Decompress

// (in, its size, out, the room's size and then the size written) -> 0 when
// the stream ended at its end mark.
GUEST_HOOK(T_LZO1X_Decompress)
{
    if (!Traced()) {
        GUEST_ORIG(T_LZO1X_Decompress)(ctx, base);
        return;
    }
    const uint32_t in = ctx.r3.u32, size = ctx.r4.u32, out = ctx.r5.u32, sizeAt = ctx.r6.u32;
    const uint32_t room = PPC_LOAD_U32(sizeAt);
    // What the stream decodes to, before the title's decoder writes over
    // anything: only its size and whether it decodes are kept across the call.
    size_t expected = 0;
    bool decodes = false;
    uint32_t sum = 2166136261u;
    {
        std::vector<uint8_t> reference(room);
        decodes = lzo1x::Decode(base + in, size, reference.data(), reference.size(), expected);
        for (size_t i = 0; decodes && i < expected; ++i) sum = (sum ^ reference[i]) * 16777619u;
    }
    const unsigned first = size ? PPC_LOAD_U8(in) : 0;

    GUEST_ORIG(T_LZO1X_Decompress)(ctx, base);

    const uint32_t written = PPC_LOAD_U32(sizeAt);
    uint32_t madeSum = 2166136261u;
    for (uint32_t i = 0; i < written && i < room; ++i) madeSum = (madeSum ^ PPC_LOAD_U8(out + i)) * 16777619u;
    if (decodes)
        LOGI("dispatch: " GUEST_NAME(T_LZO1X_Decompress) " (LZO1X): %u bytes in, the first %02X: returned %d with %u bytes;"
             " the stream decodes to %zu: %s", size, first, ctx.r3.s32, written, expected,
             ctx.r3.s32 == 0 && written == expected && madeSum == sum ? "right" : "WRONG");
    else
        LOGI("dispatch: " GUEST_NAME(T_LZO1X_Decompress) " (LZO1X): %u bytes in, the first %02X: returned %d with %u bytes;"
             " the stream is not one the format's decoder takes in %u bytes of room", size, first, ctx.r3.s32, written, room);
}

#endif

#endif

void dispatch_trace::BeforeStart(PPCContext& ctx, uint8_t* base)
{
#if MW2_DIAGNOSTICS && defined(T_CG_GetOpposingTeamName) && defined(T_CG_GetTeamName)
    if (!Traced()) return;
    // Every team with every index, through the hook above, which writes the
    // line: the function reads nothing but its two registers.
    const PPCContext saved = ctx;
    t_asked = true;
    for (uint32_t team = 0; team < 4; ++team) {
        for (uint32_t index = 0; index < 4; ++index) {
            ctx = saved;
            ctx.r1.u64 = saved.r1.u32 - 0x100;
            ctx.r3.u64 = team;
            ctx.r4.u64 = index;
            GUEST_FUNC(T_CG_GetOpposingTeamName)(ctx, base);
        }
    }
    t_asked = false;
    ctx = saved;
#elif MW2_DIAGNOSTICS && defined(T_LZO1X_Decompress)
    if (!Traced()) return;
    std::vector<uint8_t> decoded;
    const std::vector<uint8_t> stream = lzo1x::EveryInstruction(decoded);
    // Room past both: a decoder that copies in strides reads and writes a
    // little past what it uses.
    constexpr uint32_t kSlack = 64;
    const uint32_t in = kernel::AllocateGuest(uint32_t(stream.size()) + kSlack, 16);
    const uint32_t out = kernel::AllocateGuest(uint32_t(decoded.size()) + kSlack, 16);
    const uint32_t sizeAt = kernel::AllocateGuest(4, 4);
    if (!in || !out || !sizeAt) {
        LOGW("dispatch: no guest memory for the LZO1X stream of every instruction");
        return;
    }
    std::memset(base + in, 0, stream.size() + kSlack);
    std::memcpy(base + in, stream.data(), stream.size());
    std::memset(base + out, 0, decoded.size() + kSlack);
    PPC_STORE_U32(sizeAt, uint32_t(decoded.size()) + kSlack);

    const PPCContext saved = ctx;
    ctx.r1.u64 = saved.r1.u32 - 0x100;
    ctx.r3.u64 = in;
    ctx.r4.u64 = stream.size();
    ctx.r5.u64 = out;
    ctx.r6.u64 = sizeAt;
    ctx.r7.u64 = 0;
    GUEST_ORIG(T_LZO1X_Decompress)(ctx, base);
    const int32_t status = ctx.r3.s32;
    ctx = saved;

    const uint32_t written = PPC_LOAD_U32(sizeAt);
    size_t same = 0;
    while (same < decoded.size() && same < written && base[out + same] == decoded[same]) ++same;
    const bool right = status == 0 && written == decoded.size() && same == decoded.size();
    if (right)
        LOGI("dispatch: " GUEST_NAME(T_LZO1X_Decompress) " (LZO1X) on the stream of every instruction (%zu bytes, the 768"
             " cases): returned %d with %u bytes, the %zu the format's decoder makes of it, byte for byte: right",
             stream.size(), status, written, decoded.size());
    else
        LOGI("dispatch: " GUEST_NAME(T_LZO1X_Decompress) " (LZO1X) on the stream of every instruction (%zu bytes, the 768"
             " cases): returned %d with %u bytes, the first %zu as the format's decoder makes them, which makes %zu: WRONG",
             stream.size(), status, written, same, decoded.size());
    kernel::FreeGuest(sizeAt);
    kernel::FreeGuest(out);
    kernel::FreeGuest(in);
#else
    (void)ctx;
    (void)base;
#endif
}
