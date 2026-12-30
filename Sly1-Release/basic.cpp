#include "basic.h"
#include "gc.h"
#include <atomic>
#include <cstdint>
#include <new>

void GetBasicCid(BASIC* pbasic, CID* pcid)
{
	*pcid = pbasic->pvtbasic->cid;
}

// A class and all it derives from, one bit each. The game asks this many thousand times a picture, so the way up is
// walked once for every class. (Every translation unit has its own copy of the tables above; the class id is the same.)
constexpr unsigned CCID = 192;
static_assert(CID_SMA < CCID);
struct ANCESTORS
{
    std::atomic<bool> fKnown{false};
    std::atomic<std::uint64_t> agrf[CCID / 64]{};
};
static ANCESTORS s_aancestors[CCID];

bool FIsBasicDerivedFrom(const BASIC* basic, CID cid)
{
    if (!basic || !basic->pvtbasic) return false;

    const VTBASIC *pvt = basic->pvtbasic;
    if (pvt->cid == cid) return true;
    if ((unsigned)pvt->cid >= CCID || (unsigned)cid >= CCID) return false;

    ANCESTORS& ancestors = s_aancestors[pvt->cid];
    if (!ancestors.fKnown.load(std::memory_order_acquire)) {
        for (; pvt; pvt = (const VTBASIC*)pvt->pvtSuper)
            if ((unsigned)pvt->cid < CCID)
                ancestors.agrf[pvt->cid / 64].fetch_or(std::uint64_t(1) << (pvt->cid % 64), std::memory_order_relaxed);
        ancestors.fKnown.store(true, std::memory_order_release);
    }
    return ancestors.agrf[cid / 64].load(std::memory_order_relaxed) >> (cid % 64) & 1;
}

void EnsureBasicSidebag(BASIC* pbasic)
{
    if (pbasic == nullptr)
        return;

    CSidebag* const psidebag = pbasic->psidebag.get();
    const std::uintptr_t sidebagAddress = reinterpret_cast<std::uintptr_t>(psidebag);
    // A live sidebag sits at its allocation's alignment: 16 bytes with MSVC's and libstdc++'s make_shared, but only
    // CSidebag's own alignment with libc++'s (macOS, iOS, Android), whose control block puts it 8 bytes past a
    // 16-byte boundary. Checking 16 there took every sidebag for corrupt and replaced it, losing its options.
#if defined(_LIBCPP_VERSION)
    constexpr std::uintptr_t kSidebagAlignMask = alignof(CSidebag) - 1u;
#else
    constexpr std::uintptr_t kSidebagAlignMask = 0x0fu;
#endif
    const bool fCorrupt = psidebag != nullptr &&
        (sidebagAddress < 0x10000u || (sidebagAddress & kSidebagAlignMask) != 0u);

    if (fCorrupt)
    {
        // Do not assign/reset a corrupted shared_ptr: that would dereference
        // its equally corrupted control block. Reconstruct it in place.
        std::construct_at(&pbasic->psidebag, PsidebagNew());
    }
    else if (psidebag == nullptr)
    {
        pbasic->psidebag = PsidebagNew();
    }

    if (pbasic->psidebag != nullptr)
        g_gc.AddRootSidebag(pbasic->psidebag.get());
}
