#include "frame.h"
#include <vector>


namespace
{
// Every frame there is, in a ring. A procedure defined in a frame holds that
// frame and is held by it, so counting owners alone never frees one.
struct KnownFrame : CFrame
{
    static inline KnownFrame* first = nullptr;
    KnownFrame* before = nullptr;
    KnownFrame* next = nullptr;

    KnownFrame() : CFrame()
    {
        next = first;
        if (first != nullptr)
            first->before = this;
        first = this;
    }

    ~KnownFrame()
    {
        if (next != nullptr)
            next->before = before;
        (before != nullptr ? before->next : first) = next;
    }

    KnownFrame(const KnownFrame&) = delete;
    KnownFrame& operator=(const KnownFrame&) = delete;
};
}

std::shared_ptr <CFrame> PframeNew()
{
    return std::make_shared <KnownFrame>();
}

void FreeFrames()
{
    std::vector<std::shared_ptr<CFrame>> frames;
    for (auto* frame = KnownFrame::first; frame != nullptr; frame = frame->next)
        if (auto owner = frame->weak_from_this().lock())
            frames.push_back(std::move(owner));

    for (const auto& frame : frames)
    {
        for (int i = 0; i < frame->m_cvarb && i < 64; ++i)
            frame->m_avarb[i].ref = CRef{};
        frame->m_cvarb = 0;
        for (int i = 0; i < 4; ++i)
        {
            frame->m_apframeParent[i] = nullptr;
            frame->m_apframeParentOwner[i].reset();
        }
        frame->m_cpframeParent = 0;
    }
}

void CFrame::RefAddBinding(SYMID symid, CRef* pref)
{
    int index = m_cvarb++;

    VARB& varb = m_avarb[index];

    varb.symid = symid;
    varb.ref = *pref;

}

CRef CFrame::RefSetBinding(SYMID symid, CRef* pref)
{
    CRef ret;

    CRef* existing = PrefFindBinding(symid, 1);

    if (existing != nullptr && pref != nullptr)
        *existing = *pref;


    ret.SetTag(TAGK_Void);
    return ret;
}

int CFrame::FFindBinding(SYMID symid, int fRecursive, CRef* pref)
{
    CRef* found = PrefFindBinding(symid, fRecursive);

    if (found == nullptr)
    {
        return 0;
    }


    if (pref != nullptr)
        *pref = *found;

    return 1;
}

CRef* CFrame::PrefFindBinding(SYMID symid, int fRecursive)
{
    m_fVisited = 1;

    for (int i = 0; i < m_cvarb; i++)
    {
        if (m_avarb[i].symid == symid)
        {
            m_fVisited = 0;
            return &m_avarb[i].ref;
        }
    }

    if (fRecursive)
    {
        for (int i = 0; i < m_cpframeParent; i++)
        {
            CFrame* parent = m_apframeParent[i];

            if (parent == nullptr)
                continue;

            if (parent->m_fVisited)
                continue;

            CRef* found = parent->PrefFindBinding(symid, fRecursive);

            if (found != nullptr)
            {
                m_fVisited = 0;
                return found;
            }
        }
    }

    m_fVisited = 0;
    return nullptr;
}

void CFrame::SetSingleParent(CFrame* pframeParent)
{
    m_apframeParent[0] = pframeParent;
	m_apframeParentOwner[0] = pframeParent != nullptr
		? pframeParent->weak_from_this().lock()
		: std::shared_ptr<CFrame>{};
    m_cpframeParent = 1;
}

void CFrame::AddParent(CFrame* pframeParent)
{
	if (pframeParent == nullptr || m_cpframeParent >= 4)
		return;

    m_apframeParent[m_cpframeParent] = pframeParent;
	m_apframeParentOwner[m_cpframeParent] = pframeParent->weak_from_this().lock();
    ++m_cpframeParent;
}

void CFrame::AddParent(const std::shared_ptr<CFrame>& pframeParent)
{
	if (!pframeParent || m_cpframeParent >= 4)
		return;

	const int index = m_cpframeParent++;
	m_apframeParent[index] = pframeParent.get();
	m_apframeParentOwner[index] = pframeParent;
}

void CFrame::CloneTo(CFrame* pframeClone)
{
    pframeClone->m_cpframeParent = m_cpframeParent;

    for (int i = 0; i < m_cpframeParent && i < 4; ++i)
    {
        pframeClone->m_apframeParent[i] = m_apframeParent[i];
		pframeClone->m_apframeParentOwner[i] = m_apframeParentOwner[i];
    }

    pframeClone->m_cvarb = m_cvarb;
    pframeClone->m_fVisited = m_fVisited;

    for (int i = 0; i < m_cvarb && i < 64; ++i)
    {
        pframeClone->m_avarb[i].symid = m_avarb[i].symid;
        m_avarb[i].ref.CloneTo(&pframeClone->m_avarb[i].ref, pframeClone);
    }
}
