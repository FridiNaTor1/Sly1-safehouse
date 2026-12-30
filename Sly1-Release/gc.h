#pragma once
#include <vector>

class CGc 
{
    public:
    int m_cpframeRoot;
    std::vector<class CFrame*> m_apframeRoot;
    int m_cpsidebagRoot;
    std::vector<class CSidebag*> m_apsidebagRoot;
    int m_cpframeStack;
    class CFrame *m_apframeStack[512];
    int m_cppairStack;
    class CPair *m_appairStack[256];
    int m_cpprocStack;
    class CProc *m_approcStack[1024];

    void Startup();
    void AddRootFrame(CFrame* pframe);
    void AddRootSidebag(CSidebag* pSidebag);
    void ShutDown();
};

extern CGc g_gc;