#pragma once
#include "blot.h"
#include "util.h"
#include <map>

enum TVS
{
    TVS_Nil = -1,
    TVS_Listen = 0,
    TVS_Talk = 1,
    TVS_Max = 2
};
enum TVGS : int
{
    TVGS_Nil = -1,
    TVGS_Opening = 0,
    TVGS_Open = 1,
    TVGS_Closing = 2,
    TVGS_Closed = 3,
    TVGS_Max = 4
};

struct TVB
{
    float xCurveTop;
    float xCurveBottom;
    float yTop;
    float yBottom;
    glm::vec4 rgbaBase;
    glm::vec4 rgbaCur;
    float uDistort;
    float uDistortTarget;
    SMP smpDistort;
};

struct TV : public BLOT
{
    TVS tvs;
    float tTvs;
    TVGS tvgs;
    float tTvgs;
    struct SPEAKER* pspeaker;
    struct SPEAKER* pspeakerDraw;
    class ALO* paloReplace;
    struct LIGHT* plight;
    TVB atvb[57];
    float xCurveCenter;
    float xFlatBase;
    float dsOutline;
    float dsOutlineTarget;
    float uInterfere;
    float uInterfereTarget;
    SMP smpInterfere;
    float uUnwind;
    bool speakerPresentation = false;
    bool drawPresentation = false;
    bool followSpeakerMotion = false;
    bool replacementPresentation = false;
    SPEAKER* presentationSource = nullptr;
    std::map<SPEAKER*, SPEAKER*> presentationSpeakers;
};

void StartupTvLeft(TV* ptvleft);
void StartupTvRight(TV* ptvright);
void InitTv(TV* ptv, BLOTK blotk);
void ResizeTvForFramebuffer(TV* ptv);
void ResizeTvUiForFramebuffer();
void PostTvLoad(TV* ptv);
void GetTvItvbMinMax(TV* ptv, int* pitvbDrawMin, int* pitvbDrawMax);
void OnTvReset(TV* ptv);
void SetTvBlots(TV* ptv, BLOTS blots);
void SetTvTvgs(TV* ptv, TVGS tvgs);
void SetTvReplace(TV* ptv, ALO* paloReplace);
void SetTvReplacePresentation(TV* ptv, ALO* paloReplace);
void AcceptTvSpeaker(TV* ptv);
void UpdateTv(TV* ptv);
void RenderTv(TV* ptv);
void PreTvContext(RPL* prpl);
void PostTvContext(RPL* prpl);
void DrawTv(TV* ptv);
void SetTvTvs(TV* ptv, TVS tvs);
void SetTvSpeaker(TV* ptv, SPEAKER* pspeaker);
void SetTvSpeakerPresentation(TV* ptv, SPEAKER* pspeaker);
void RouteTvPresentationPacket(RPL* packet, TV* tv);
void DrawTvArea(TV* ptv);
void DrawTvBands(TV* ptv);
void DrawTvOutline(TV* ptv);
void FreeTvGL();

extern TV g_tvRight;
extern TV g_tvLeft;
// Non-null only while DrawSw is executing the ordered
// PreTvContext -> speaker globs -> PostTvContext range for this TV.
extern TV* g_ptvDrawContext;
// Set only while a presentation portrait submits its geometry. CPU packets
// carry the context; gameplay actor globs and GPU RO layouts stay unchanged.
extern TV* g_ptvRenderContext;
