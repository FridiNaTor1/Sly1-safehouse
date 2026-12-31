#ifdef CANE_MULTIPLAYER
#include "network/players.h"
#endif
#include "freeze.h"
#include "alo.h"

void RemergeSwObject(SW* psw, ALO* palo)
{
    if (palo->fRemerge)
        return;

    // Imported scenes can activate more than the original 1,024 queued
    // objects before the next simulation step drains the freeze merges.
    // The queue stores object pointers, so growing it cannot move its actors.
    if (size_t(psw->cpaloRemerge) >= psw->apaloRemerge.size())
        psw->apaloRemerge.resize(size_t(psw->cpaloRemerge) + 1);
    psw->apaloRemerge[psw->cpaloRemerge] = palo;
    psw->cpaloRemerge++;
    palo->fRemerge = true;
}

void MergeSwGroup(SW* psw, MRG* pmrg)
{
    int ipaloFirst = 0;

    // A clip's group holds what were roots when it began. One that is carried
    // since then (a barrel somebody got into) has no freeze group of its own.
    while (ipaloFirst < pmrg->apalo.size() &&
        (!FIsLoInWorld(pmrg->apalo[ipaloFirst]) || !pmrg->apalo[ipaloFirst]->paloFreezeRoot))
        ++ipaloFirst;

    if (ipaloFirst >= pmrg->apalo.size())
        return;

    ALO* paloFreezeRootBase = pmrg->apalo[ipaloFirst]->paloFreezeRoot;

    for (int ipalo = ipaloFirst; ipalo < pmrg->apalo.size(); ++ipalo)
    {
        ALO* palo = pmrg->apalo[ipalo];

        if (FIsLoInWorld(palo) && palo->paloFreezeRoot)
            MergeSwFreezeGroups(psw, paloFreezeRootBase, palo->paloFreezeRoot);
    }
}

void AddSwMergeGroup(SW* psw, MRG* pmrg)
{
    if (pmrg == nullptr)
        return;

    for (std::size_t i = 0; i < pmrg->apalo.size(); ++i)
        ALO* palo = pmrg->apalo[i];

    if (pmrg->apalo.size() <= 1)
        return;

    for (ALO* palo : pmrg->apalo)
    {
        if (palo->cpmrg < 4)
        {
            palo->apmrg[palo->cpmrg] = pmrg;
            ++palo->cpmrg;
        }
    }

    MergeSwGroup(psw, pmrg);
}
void RemoveFromArray(int* count, void** items, void* item)
{
    for (int i = *count - 1; i >= 0; --i)
    {
        if (items[i] != item)
            continue;

        const int moveCount = *count - i - 1;

        if (moveCount > 0)
            std::memmove(&items[i], &items[i + 1], moveCount * sizeof(void*));

        --(*count);
        return;
    }
}

void RemoveSwMergeGroup(SW* psw, MRG* pmrg)
{
    if (pmrg->apalo.size() <= 1)
        return;

    for (int i = 0; i < pmrg->apalo.size(); ++i)
    {
        ALO* palo = pmrg->apalo[i];

        RemoveFromArray(&palo->cpmrg, (void**)palo->apmrg, pmrg);
    }

    for (int i = 0; i < pmrg->apalo.size(); ++i)
    {
        ALO* freezeRoot = pmrg->apalo[i]->paloFreezeRoot;

        if (freezeRoot)
        {
            SplinterSwFreezeGroup(psw, freezeRoot);
            return;
        }
    }
}

void RemergeSwObjects(SW* psw)
{
    for (int ipalo = psw->cpaloRemerge - 1; ipalo >= 0; ipalo--)
    {
        ALO* palo = psw->apaloRemerge[ipalo];
        ALO* paloFreezeRoot = palo->paloFreezeRoot;

        palo->fRemerge = false;

        if (paloFreezeRoot == palo)
        {
            for (int ipmrg = paloFreezeRoot->cpmrg - 1; ipmrg >= 0; ipmrg--)
            {
                MRG* pmrg = paloFreezeRoot->apmrg[ipmrg];
                MergeSwGroup(psw, pmrg);
            }
        }
    }

    psw->cpaloRemerge = 0;
}

void RefreezeSwObjects(SW* psw)
{
#ifdef CANE_MULTIPLAYER
    if (cane::coop::playersActive()) cane::coop::refreshSceneActors(psw);
#endif
    for (ALO* freezeRoot = psw->dlMRD.paloFirst; freezeRoot != nullptr; freezeRoot = freezeRoot->dleMRD.paloNext)
    {
        if (freezeRoot->paloFreezeRoot != freezeRoot)
            continue;

        // (a resting root of a converted map is busy for the drawing, but in SW::dlRestSo)
        if (freezeRoot->customMapResting)
            continue;

        ALO* first = freezeRoot->dlFreeze.paloFirst;
        bool shouldBeBusy = false;
        for (ALO* palo = first; palo != nullptr; palo = palo->dleFreeze.paloNext)
        {
            if (palo->freezeMode == FREEZEMODE_AlwaysBusy)
            {
                shouldBeBusy = true;
                break;
            }

            if (palo->freezeMode == FREEZEMODE_AlwaysFrozen)
            {
                shouldBeBusy = false;
                break;
            }

#ifdef CANE_MULTIPLAYER
            if (cane::coop::playersActive())
            {
                if (cane::coop::gameplayNearby(palo))
                {
                    shouldBeBusy = true;
                    break;
                }
                continue;
            }
#endif
            if ((palo->grfzon & g_pcm->grfzon) != g_pcm->grfzon)
                continue;

            /*if (g_cmlk == CMLK_Grfzon)
            {
                shouldBeBusy = true;
                break;
            }*/

            const float radius = palo->sMRD + palo->sRadiusRenderAll;
            glm::vec3 delta;

            delta = palo->xf.posWorld - g_pcm->pos;

            const float distSq = glm::dot(delta, delta);

            if (distSq <= radius * radius)
            {
                shouldBeBusy = true;
                break;
            }
        }

        for (ALO* palo = first; palo != nullptr; palo = palo->dleFreeze.paloNext)
        {
            if (palo->fBusy == shouldBeBusy)
                continue;

            if (shouldBeBusy)
            {
                FreezeAloHierarchy(palo, false);
                AppendDlEntry(&psw->dlBusy, palo);

                if ((palo->pvtlo->grfcid & 2U) != 0)
                    AppendDlEntry(&psw->dlBusySo, palo);
            }
            else
            {
                FreezeAloHierarchy(palo, true);
                RemoveDlEntry(&psw->dlBusy, palo);

                if ((palo->pvtlo->grfcid & 2U) != 0)
                    RemoveDlEntry(&psw->dlBusySo, palo);
            }

            palo->fBusy = shouldBeBusy;
        }
    }
}

void MergeSwFreezeGroups(SW* psw, ALO* freezeGroup1, ALO* freezeGroup2)
{
    if (freezeGroup1 == freezeGroup2)
        return;

    // Move every object in group 2 over to group 1.
    for (ALO* palo = freezeGroup2->dlFreeze.paloFirst; palo != nullptr; palo = palo->dleFreeze.paloNext)
        palo->paloFreezeRoot = freezeGroup1;

    // Append group 2's freeze list into group 1's freeze list.
    MergeDl(&freezeGroup1->dlFreeze, &freezeGroup2->dlFreeze);
}

void SplinterSwFreezeGroup(SW* psw, ALO* paloFreezeRoot)
{
    // Replica props can be detached by a host snapshot without entering the
    // local simulation's freeze lists. Removing such a prop has no group to
    // split (notably deployed decoys/mines during level unload).
    if (!paloFreezeRoot) return;
    DLI dli{};

    dli.m_pdl = &paloFreezeRoot->dlFreeze;
    dli.m_ibDle = paloFreezeRoot->dlFreeze.ibDle;
    dli.m_pdliNext = s_pdliFirst;

    ALO* palo = paloFreezeRoot->dlFreeze.paloFirst;

    if (palo != nullptr)
        dli.m_ppv = reinterpret_cast<void**>(reinterpret_cast<char*>(palo) + dli.m_ibDle);
    else
        dli.m_ppv = reinterpret_cast<void**>(&paloFreezeRoot->dlFreeze.paloFirst);

    s_pdliFirst = &dli;

    while (palo != nullptr)
    {
        if (palo != paloFreezeRoot)
        {
            RemoveDlEntry(&paloFreezeRoot->dlFreeze, palo);

            palo->paloFreezeRoot = palo;
            palo->dlFreeze.paloFirst = palo;
            palo->dlFreeze.paloLast = palo;
        }

        RemergeSwObject(psw, palo);

        /*
         * RemoveDlEntry updates dli.m_ppv when the current entry is
         * removed, so this reads the correct next object.
         */
        palo = static_cast<ALO*>(*dli.m_ppv);

        if (palo != nullptr)
            dli.m_ppv = reinterpret_cast<void**>(reinterpret_cast<char*>(palo) + dli.m_ibDle);
    }

    s_pdliFirst = dli.m_pdliNext;
}

void FreezeAloHierarchy(ALO* palo, int freeze)
{
    if (palo == nullptr)
        return;

    if (palo->pvtalo->pfnFreezeAlo != nullptr)
        palo->pvtalo->pfnFreezeAlo(palo, freeze);

    for (ALO* child = palo->dlChild.paloFirst; child != nullptr; child = child->dleChild.paloNext)
    {
        if ((child->pvtlo->grfcid & 1) != 0)
            FreezeAloHierarchy(child, freeze);
    }
}

void UpdateSwBusyList(SW* psw)
{
    RemergeSwObjects(psw);
    RefreezeSwObjects(psw);
}
