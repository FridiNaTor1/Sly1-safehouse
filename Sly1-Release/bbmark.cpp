#include "bbmark.h"
#include "mark.h"
#include <unordered_map>
#include <vector>
#ifdef CANE_MULTIPLAYER
#include "network/authority.h"
#include "network/engine.h"
#include "network/custom_map_rest.h"
#include "network/custom_map_runtime.h"
#include "network/owner_locks.h"
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <stdexcept>
#include <iostream>
#endif

void RecalcSwOxfFilterForObject(SW* psw, SO* pso)
{
    pso->grfpvaXpValid = 0;

    for (OXA* otherOxa = psw->poxaAlloc; otherOxa != nullptr; otherOxa = otherOxa->poxaNext)
    {
        SO* other = otherOxa->pso;

        if (other == pso)
            continue;

        const int ignoreFromObject = pso->pvtso->pfnFIgnoreSoIntersection(pso, other);
        const int ignoreFromOther = other->pvtso->pfnFIgnoreSoIntersection(other, pso);
        const bool ignoreIntersection = ignoreFromObject || ignoreFromOther;

        constexpr OXF OXF_IgnoreIntersection = 0x08;

        const OXF oxfAdd    = ignoreIntersection ? 0x00 : OXF_IgnoreIntersection;
        const OXF oxfRemove = ignoreIntersection ? OXF_IgnoreIntersection : 0x00;

        UpdateSwPox(psw, pso->poxa, otherOxa, oxfAdd, oxfRemove);
    }
}

void UpdateSwPox(SW* psw, OXA* poxa0, OXA* poxa1, OXF oxfAdd, OXF oxfRemove)
{
    constexpr int MaxOxa = MAX_OXA;

    const int i0 = static_cast<int>(poxa0 - psw->aoxa.data());
    const int i1 = static_cast<int>(poxa1 - psw->aoxa.data());

    uint8_t& flags01 = psw->aaoxf[i0 * MaxOxa + i1];
    uint8_t& flags10 = psw->aaoxf[i1 * MaxOxa + i0];
    uint8_t flags = static_cast<uint8_t>((flags01 | oxfAdd) & ~oxfRemove);

    flags01 = flags;
    flags10 = flags;

    const bool shouldHavePair = ((flags & 0x0f) == 0x0f) || ((flags & 0x40) != 0);
    const bool hasPair = (flags & 0x80) != 0;

    if (shouldHavePair && !hasPair)
    {
        flags = static_cast<uint8_t>(flags | 0x80);

        flags01 = flags;
        flags10 = flags;

        OX* pox0 = PoxAddSw(psw, poxa0, poxa1);
        OX* pox1 = PoxAddSw(psw, poxa1, poxa0);

        pox0->poxOther = pox1;
        pox1->poxOther = pox0;
    }
    else if (!shouldHavePair && hasPair)
    {
        flags = static_cast<uint8_t>(flags & ~0x80);

        flags01 = flags;
        flags10 = flags;

        OX* pox0 = PoxRemoveSw(psw, poxa0, poxa1);
        OX* pox1 = PoxRemoveSw(psw, poxa1, poxa0);

        if (pox0 != nullptr && pox0->pxp != nullptr)
        {
            FreeSwXpList(psw, pox0->pxp);

            if (!pox0->psoOther->fLockedAll)
                ResolveAlo(pox0->psoOther);

            if (pox1 != nullptr && !pox1->psoOther->fLockedAll)
                ResolveAlo(pox1->psoOther);
        }

        FreeSwOx(psw, pox0);
        FreeSwOx(psw, pox1);
    }
}

OX* PoxAddSw(SW* psw, OXA* poxa, OXA* poxaOther)
{
    OX* pox = nullptr;

    if (!psw->apoxFree.empty())
    {
        pox = psw->apoxFree.back();
        psw->apoxFree.pop_back();
        *pox = OX{};
    }
    else
    {
        psw->aox.emplace_back();
        pox = &psw->aox.back();
    }

    pox->pxp = nullptr;
    pox->psoOther = poxaOther->pso;
    pox->poxOther = nullptr;
    pox->poxNext = poxa->pox;

    poxa->pox = pox;
    return pox;
}

OX* PoxRemoveSw(SW* psw, OXA* poxa, OXA* poxaOther)
{
    OX** ppox = &poxa->pox;

    while (*ppox != nullptr)
    {
        OX* pox = *ppox;

        if (pox->psoOther == poxaOther->pso)
        {
            *ppox = pox->poxNext;
            pox->poxNext = nullptr;
            return pox;
        }

        ppox = &pox->poxNext;
    }

    return nullptr;
}

void FreeSwOx(SW* psw, OX* pox)
{
    if (pox == nullptr)
        return;

    *pox = OX{};
    psw->apoxFree.push_back(pox);
}

int IoxaFromPoxa(SW* psw, OXA* poxa)
{
    OXA* first = psw->aoxa.data();
    OXA* last = first + psw->aoxa.size();

    assert(poxa >= first);
    assert(poxa < last);

    return static_cast<int>(poxa - first);
}

void UpdateSwAaox(SW* psw)
{
    if (psw->cpsoRoot == 0)
        return;

    if (psw->fAaoxValid)
        return;

    OXF oxfAxis = 1;

    for (int axis = 0; axis < AXIS_COUNT; axis++)
    {
        OBR* aobr = psw->aaobr.data() + axis * BOUNDS_PER_AXIS;
        const int cobr = psw->cpsoRoot * 2;

        for (int iobr = 1; iobr < cobr; iobr++)
        {
            OBR obrMoving = aobr[iobr];
            const float sMoving = *obrMoving.ps;

            int iPrev = iobr - 1;

            while (iPrev >= 0 && sMoving < *aobr[iPrev].ps)
            {
                OBR& obrCrossed = aobr[iPrev];

                if (obrMoving.obrf != obrCrossed.obrf)
                {
                    if (obrMoving.obrf == OBRF_Min)
                    {
                        // Moving min left across another object's max: overlap starts on this axis.
                        UpdateSwPox(psw, obrMoving.pso->poxa, obrCrossed.pso->poxa, oxfAxis, 0);
                    }
                    else
                    {
                        // Moving max left across another object's min: overlap ends on this axis.
                        UpdateSwPox(psw, obrMoving.pso->poxa, obrCrossed.pso->poxa, 0, oxfAxis);
                    }
                }

                aobr[iPrev + 1] = aobr[iPrev];
                iPrev--;
            }

            aobr[iPrev + 1] = obrMoving;
        }

        oxfAxis = static_cast<OXF>(oxfAxis << 1);
    }

    psw->fAaoxValid = 1;
}

namespace {
void RecalcSwXpAllForOwner(SW* psw, int fCenterXp,bool (*owned)(ALO*))
{
    UpdateSwAaox(psw);

    // An owner pass rebuilds only pairs with an owned side. Contact marking
    // cannot hand a container over, so evaluate ownership once per
    // broadphase root for the pair pass instead of for each pair: converted
    // maps keep hundreds of busy fixed-scenery roots with over a hundred
    // thousand mutual pairs that never involve the owner. Foreign roots
    // without an owned partner skip their pair lists. The internal/adjust
    // passes below still ask after each callback, as before.
    static thread_local std::vector<SO*> ownedRoots;
    // Their pairs, seen from the partner: a cell of fixed scenery overlaps
    // thousands of others, so its own list is not searched for the owner.
    static thread_local std::unordered_map<const SO*,std::vector<OX*>> partners;
    ownedRoots.clear();partners.clear();
    const auto ownedRoot=[](const SO* pso){return std::find(ownedRoots.begin(),ownedRoots.end(),pso)!=ownedRoots.end();};
#ifdef CANE_MULTIPLAYER
    // Which of two bodies asks for their contacts: at the host of an online level the older one, and not whichever
    // the memory happened to put first
    const bool byAge=cane::coop::onlineHost();
    const auto before=[byAge](const SO* a,const SO* b){return byAge ? a->worldNumber<b->worldNumber : a<b;};
    if (owned)
    {
        for (OXA* poxa = psw->poxaAlloc; poxa != nullptr; poxa = poxa->poxaNext)
            if (poxa->pso && !cane::coop::customMapImmutableObject(poxa->pso) && owned(poxa->pso))
                ownedRoots.push_back(poxa->pso);
        for (SO* pso = psw->dlBusySo.psoFirst; pso != nullptr; pso = pso->dleBusySo.psoNext)
            if (!ownedRoot(pso) && !cane::coop::customMapImmutableObject(pso) && owned(pso))
                ownedRoots.push_back(pso);
        for (SO* pso : ownedRoots)
            if (pso->poxa)
                for (OX* pox = pso->poxa->pox; pox != nullptr; pox = pox->poxNext)
                    partners[pox->psoOther].push_back(pox->poxOther);
    }
#else
    const auto before=[](const SO* a,const SO* b){return a<b;};
#endif

    for (SO* pso = psw->dlBusySo.psoFirst; pso != nullptr; pso = pso->dleBusySo.psoNext)
    {
        if (pso->grfpvaXpValid == 7)
            continue;

        if (pso->fNoXpsAll)
            continue;

        pso->fRecalcSwXpAll = 1;
        const bool foreign=owned && !ownedRoot(pso);
        const auto partner=foreign ? partners.find(pso) : partners.end();
        if (foreign && partner==partners.end())
            continue;

        size_t ipox=0;
        const auto next=[&](OX* pox){return !foreign ? pox->poxNext : ++ipox<partner->second.size() ? partner->second[ipox] : nullptr;};
        for (OX* pox = foreign ? partner->second.front() : pso->poxa->pox; pox != nullptr; pox = next(pox))
        {
            SO* apso[2];
            apso[0] = pso;
            apso[1] = pox->psoOther;

            SO* psoOther = apso[1];

            // Keep the outer support pass: its pose can be dirty while the
            // owner's pose is valid, and pointer ordering can defer the pair
            // to this side. Only unrelated inner pairs may be deferred.
            if(foreign && !ownedRoot(psoOther)) continue;

            if (before(psoOther, pso) && psoOther->grfpvaXpValid != 7 && psoOther->fBusy)
                continue;

            if (psoOther->fNoXpsAll)
                continue;

            psoOther->fRecalcSwXpAll = 1;

            if ((pso->grfpvaXpValid & 1) != 0)
            {
                if ((psoOther->grfpvaXpValid & 1) == 0)
                {
                    XP* pxpFirst = pox->pxp;

                    if (pxpFirst != nullptr)
                        FreeSwXpList(psw, pxpFirst);

                    XP* pxpNew = PxpMarkSwContactsRoot(psw, apso, fCenterXp);


                    pox->pxp = pxpNew;
                    pox->poxOther->pxp = pxpNew;

                    if ((pxpFirst == nullptr) != (pxpNew == nullptr))
                    {
                        if (!pso->fLockedAll)
                            ResolveAlo(pso);

                        if (!psoOther->fLockedAll)
                            ResolveAlo(psoOther);
                    }
                }
                else
                {
                    for (XP* pxp = pox->pxp; pxp != nullptr; pxp = pxp->pxpNext)
                        RecalcSwXpMovement(psw, 1, &pxp);
                }
            }
            else
            {
                XP* pxpFirst = pox->pxp;

                if (pxpFirst != nullptr)
                    FreeSwXpList(psw, pxpFirst);

                XP* pxpNew = PxpMarkSwContactsRoot(psw, apso, fCenterXp);


                pox->pxp = pxpNew;
                pox->poxOther->pxp = pxpNew;

                if ((pxpFirst == nullptr) != (pxpNew == nullptr))
                {
                    if (!pso->fLockedAll)
                        ResolveAlo(pso);

                    if (!psoOther->fLockedAll)
                        ResolveAlo(psoOther);
                }
            }
        }
    }

    for (SO* pso = psw->dlBusySo.psoFirst; pso != nullptr; pso = pso->dleBusySo.psoNext)
    {
        if(owned && !owned(pso)) continue;
        if ((pso->grfpvaXpValid & 4) != 0)
            continue;

        for (SO* psoPhys = pso->dlPhys.psoFirst; psoPhys != nullptr; psoPhys = psoPhys->dlePhys.psoNext)
        {
            auto pfnUpdate = psoPhys->pvtso->pfnUpdateSoInternalXps;

            if (pfnUpdate != nullptr)
                psoPhys->pvtso->pfnUpdateSoInternalXps(psoPhys);
        }

        pso->fRecalcSwXpAll = 1;
    }

    for (SO* pso = psw->dlBusySo.psoFirst; pso != nullptr; pso = pso->dleBusySo.psoNext)
    {
        if(owned && !owned(pso)) {
            // One owner contact is not a complete world contact rebuild.
            // Preserve foreign dirty bits for the next unrestricted pass.
            pso->fRecalcSwXpAll=0;
            continue;
        }
        if (pso->fRecalcSwXpAll)
        {
            for (SO* psoPhys = pso->dlPhys.psoFirst; psoPhys != nullptr; psoPhys = psoPhys->dlePhys.psoNext)
            {
                auto pfnAdjust = psoPhys->pvtso->pfnAdjustSoXps;

                if (pfnAdjust != nullptr)
                    psoPhys->pvtso->pfnAdjustSoXps(psoPhys);
            }

            pso->fRecalcSwXpAll = 0;
        }

        pso->grfpvaXpValid = 7;
    }

}
}

void RecalcSwXpAll(SW* psw,int fCenterXp)
{
    bool (*owned)(ALO*)=nullptr;
#ifdef CANE_MULTIPLAYER
    if(cane::coop::onlineOwnedSimulationTick() && cane::coop::customMapActive())
        owned=cane::coop::onlineOwnedMovementActor;
#endif
    RecalcSwXpAllForOwner(psw,fCenterXp,owned);
}

#ifdef CANE_MULTIPLAYER
void CheckOwnedContactPass()
{
    struct Check {
        std::set<ALO*> owners;
        std::map<SO*,unsigned> internal,adjusted;
        std::map<std::pair<SO*,SO*>,unsigned> marked;
    };
    static thread_local Check* current=nullptr;
    struct Restore {Check*& slot;Check* before;~Restore(){slot=before;}} restore{current,current};
    auto require=[](bool value,const char* message){if(!value)throw std::runtime_error(message);};
    {
        std::array<SO,4> supports{};
        supports[0].fLockedAll=supports[2].fLockedAll=1;
        supports[1].fLockedAll=supports[3].fLockedAll=0;
        try {
            cane::coop::OwnedSupportLocks locks;
            require(!locks.lock(&supports[0],true),"Fixed locked support was needlessly backed up");
            require(locks.lock(&supports[1],true),"Fixed unlocked support lost its temporary owner-step lock");
            require(locks.lock(&supports[2],false) && locks.lock(&supports[3],false),
                "Mutable support lock flags were treated as permanently immutable");
            require(std::all_of(supports.begin(),supports.end(),[](const SO& actor){return actor.fLockedAll;}),
                "Owner support lock did not protect every foreign body");
            throw std::runtime_error("Exercise owner-lock exception unwinding");
        } catch(const std::runtime_error& error) {
            require(std::string(error.what())=="Exercise owner-lock exception unwinding",error.what());
        }
        require(supports[0].fLockedAll && !supports[1].fLockedAll && supports[2].fLockedAll && !supports[3].fLockedAll,
            "Owner support lock unwinding changed an exact original flag");
        {
            cane::coop::OwnedSupportLocks locks;
            require(locks.lock(&supports[1],true),"Unlocked fixed support could not be re-locked on a fresh step");
            locks.restore();locks.restore();
            require(!supports[1].fLockedAll,"Explicit owner-lock restoration was not idempotent");
        }
        std::cout<<"Native owner support locks: immutable/unknown flags, temporary locks and exception restoration passed"<<std::endl;
    }
    auto pair=[](SO* a,SO* b){return a<b ? std::pair{a,b} : std::pair{b,a};};
    unsigned compared=0;
    for(unsigned ownerIndex:{0u,1u}) {
        Check check;current=&check;
        SW world{};std::array<SO,4> roots{};
        world.aoxa.resize(roots.size());world.aaoxf.resize(MAX_OXA*roots.size());
        InitDl(&world.dlBusySo,offsetof(SO,dleBusySo));
        VTSO table=g_vtso;
        table.pfnAddSoCustomXps=nullptr;
        table.pfnAddSoXps=[](SO* a,SO* b,int,int,BSP*,BSP*,XP** first) {
            auto key=a<b ? std::pair{a,b} : std::pair{b,a};++current->marked[key];
            auto* contact=AllocSwXp(a->psw);
            contact->xpk=XPK_Internal;contact->sftImpact=0;
            contact->axpd[0].psoRoot=contact->axpd[0].psoLeaf=a;
            contact->axpd[1].psoRoot=contact->axpd[1].psoLeaf=b;
            contact->pxpNext=*first;*first=contact;
        };
        table.pfnUpdateSoInternalXps=[](SO* actor){++current->internal[actor];};
        table.pfnAdjustSoXps=[](SO* actor){++current->adjusted[actor];};
        for(size_t i=0;i<roots.size();++i) {
            auto& root=roots[i];root.pvtso=&table;root.psw=&world;root.paloRoot=&root;
            root.fBusy=root.fSphere=root.fLockedAll=1;root.sRadiusAll=1;
            root.poxa=&world.aoxa[i];root.poxa->pso=&root;
            InitDl(&root.dlPhys,offsetof(SO,dlePhys));AppendDlEntry(&root.dlPhys,&root);
            AppendDlEntry(&world.dlBusySo,&root);
        }
        auto* owner=&roots[ownerIndex];auto* support=&roots[1-ownerIndex];
        check.owners.insert(owner);
        // The same forced hook-pair masks used by traversal remain present;
        // filtering does not modify broadphase pair allocation or its mirror.
        UpdateSwPox(&world,owner->poxa,support->poxa,0x40,0);
        UpdateSwPox(&world,roots[2].poxa,roots[3].poxa,0x40,0);
        const auto selected=[](ALO* actor){return current->owners.contains(actor);};
        support->grfpvaXpValid=7;
        RecalcSwXpAllForOwner(&world,0,selected);
        require(check.marked[pair(owner,support)]==1 && check.marked[pair(&roots[2],&roots[3])]==0,
            "Owner contact filter omitted fixed support or evaluated an unrelated pair");
        require(check.internal[owner]==1 && check.internal[support]==0 && check.adjusted[owner]==1 &&
            roots[2].grfpvaXpValid==0 && roots[3].grfpvaXpValid==0,
            "Owner contact filter changed unrelated internal constraints or their dirty state");
        auto* ox=PoxFromSoSo(owner,support);
        require(ox && ox->pxp && ox->poxOther->pxp==ox->pxp,"Owned contact mirror was lost");
        // A moving support owns the dirty side; owner remains fully valid.
        support->grfpvaXpValid=0;
        RecalcSwXpAllForOwner(&world,1,selected);
        require(check.marked[pair(owner,support)]==2 && owner->grfpvaXpValid==7 && support->grfpvaXpValid==0 &&
            check.internal[support]==0 && check.adjusted[support]==0 && ox->pxp==ox->poxOther->pxp,
            "Support-side owned rebuild was lost or prematurely validated foreign contacts");
        // Restore a temporary support pose: invalidation must still cause a
        // fresh owner pair, without authorizing the unrelated world pairs.
        InvalidateSwXpForObject(&world,support,7);
        RecalcSwXpAllForOwner(&world,0,selected);
        require(check.marked[pair(owner,support)]==3 && support->grfpvaXpValid==0,
            "Restored support did not rebuild the owner's contact");
        RecalcSwXpAllForOwner(&world,0,nullptr);
        require(check.marked[pair(&roots[2],&roots[3])]==1 && support->grfpvaXpValid==7 &&
            roots[2].grfpvaXpValid==7 && roots[3].grfpvaXpValid==7,
            "An unrestricted pass failed to refresh deferred foreign contacts");
        for(auto indices:{std::pair{ownerIndex,1-ownerIndex},std::pair{2u,3u}}) {
            auto* contact=PoxFromSoSo(&roots[indices.first],&roots[indices.second]);
            require(contact && contact->pxp && contact->poxOther->pxp==contact->pxp,
                "Contact filter corrupted symmetric native XP links");
            FreeSwXpList(&world,contact->pxp);contact->pxp=contact->poxOther->pxp=nullptr;
        }
        ++compared;
    }
    std::cout<<"Owned native contact dispatch: "<<compared<<" pointer orders, forced pairs, moving supports and full-pass recovery"<<std::endl;
}
#endif

void AddSwAaobrObject(SW* psw, SO* pso)
{
    int objectBoundIndex = psw->cpsoRoot * BOUNDS_PER_OBJECT;

    for (int axis = 0; axis < AXIS_COUNT; axis++)
    {
        int axisBase = axis * BOUNDS_PER_AXIS;
        OBR* bounds = psw->aaobr.data() + axisBase + objectBoundIndex;

        bounds[0].obrf = OBRF_Min; // min
        bounds[0].pso = pso;
        bounds[0].ps = &pso->posMin[axis];

        bounds[1].obrf = OBRF_Max; // max
        bounds[1].pso = pso;
        bounds[1].ps = &pso->posMax[axis];
    }

    InvalidateSwAaox(psw);
}

void RemoveSwAaobrObject(SW* psw, SO* pso)
{
    const int cobrf = psw->cpsoRoot * 2;

    for (int axis = 0; axis < AXIS_COUNT; axis++)
    {
        OBR* aobr = psw->aaobr.data() + axis * BOUNDS_PER_AXIS;

        int iMin = -1;
        int iMax = -1;

        for (int i = 0; i < cobrf; i++)
        {
            if (aobr[i].pso != pso)
                continue;

            if (aobr[i].obrf == OBRF_Min)
            {
                iMin = i;
            }
            else
            {
                iMax = i;
                break;
            }
        }

        if (iMin < 0 || iMax < 0)
            continue;

        for (int i = iMin; i < iMax - 1; i++)
            aobr[i] = aobr[i + 1];

        for (int i = iMax - 1; i < cobrf - 2; i++)
            aobr[i] = aobr[i + 2];

        aobr[cobrf - 2] = {};
        aobr[cobrf - 1] = {};
    }
}

void InvalidateSwAaox(SW* psw)
{
    psw->fAaoxValid = 0;
}

void InvalidateSwXpForObject(SW* psw, SO* pso, GRFPVA grfpvaInvalid)
{
    SO* root = (SO*)pso->paloRoot;

    if (root != nullptr)
    {
        root->grfpvaXpValid &= ~grfpvaInvalid;
#ifdef CANE_MULTIPLAYER
        if (root->customMapResting)
            cane::coop::wakeCustomMapRoot(root);
#endif
    }
}

OX* PoxFromSoSo(SO* pso, SO* psoOther)
{
    SO* psoRoot = (SO*)pso->paloRoot;
    OX* pox = psoRoot->poxa->pox;

    while (pox)
    {
        if (pox->psoOther == psoOther->paloRoot)
            return pox;

        pox = pox->poxNext;
    }

    return nullptr;
}

XP* PxpFirstFromSoSo(SO* pso, SO* psoOther)
{
    OX* pox = PoxFromSoSo(pso, psoOther);

    if (pox)
        return pox->pxp;

    return nullptr;
}
