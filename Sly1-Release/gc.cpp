#include "gc.h"
#include <algorithm>

void CGc::Startup()
{
    m_cpsidebagRoot = 0;
    m_cpframeRoot = 0;
    m_apframeRoot.clear();
    m_apsidebagRoot.clear();
}

void CGc::AddRootFrame(CFrame* pframe)
{
    if (!pframe || std::find(m_apframeRoot.begin(),m_apframeRoot.end(),pframe)!=m_apframeRoot.end()) return;
    m_apframeRoot.push_back(pframe);
    m_cpframeRoot=static_cast<int>(m_apframeRoot.size());
}

void CGc::AddRootSidebag(CSidebag* pSidebag)
{
	if (pSidebag == nullptr)
		return;

	if (std::find(m_apsidebagRoot.begin(),m_apsidebagRoot.end(),pSidebag)!=m_apsidebagRoot.end()) return;
	m_apsidebagRoot.push_back(pSidebag);
	m_cpsidebagRoot=static_cast<int>(m_apsidebagRoot.size());
}

void CGc::ShutDown()
{
    m_apframeRoot.clear();m_cpframeRoot=0;
    m_apsidebagRoot.clear();m_cpsidebagRoot=0;

    for (auto& p : m_apframeStack)
        p = nullptr;

    for (auto& p : m_appairStack)
        p = nullptr;

    for (auto& p : m_approcStack)
        p = nullptr;
}

CGc g_gc;
