#include "dialog.h"
#include "jt.h"
#include "tv.h"
#include "binoc.h"
#include "credit.h"
#include "wipe.h"
#include "call.h"
#include "speaker.h"
#include "sm.h"
#include "actseg.h"
#include "po.h"
#include "suv.h"
#include "fmv.h"
#include "debug.h"
#include "cplook.h"
#include "sw.h"
#include "pzo.h"
#include "frame.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace
{
std::size_t Utf8CharacterCount(const char* text)
{
	std::size_t count = 0;
	for (const unsigned char* cursor = reinterpret_cast<const unsigned char*>(text);
		*cursor != '\0'; ++cursor)
	{
		// UTF-8 continuation bytes do not begin a displayed code point.
		if ((*cursor & 0xc0) != 0x80)
			++count;
	}
	return count;
}
}
#ifdef CANE_MULTIPLAYER
#include "network/authority.h"
#include "network/engine.h"
#include "network/competition_engine.h"
#endif

bool FDialogCommitsGameplay(const DIALOG* pdialog)
{
    if (pdialog->execution != DialogExecution::Gameplay)
        return false;
#ifdef CANE_MULTIPLAYER
    if (cane::coop::onlineReplicaActive())
        return false;
#endif
    return true;
}

namespace
{
#ifdef CANE_MULTIPLAYER
    constexpr uint64_t nativeAudioGeneration=UINT64_MAX;
    uint64_t nextNativeAudioTicket=0;
    std::vector<const char*> DialogVagDescriptors(const DIALOG* dialog) {
        if(dialog->cde<0 || dialog->cde>127 || size_t(dialog->cde)!=dialog->ade.size())
            throw std::runtime_error("Invalid native dialogue event catalogue");
        std::vector<const char*> result;
        for(const auto& event:dialog->ade)if(event.dek==DEK_PreloadVag)
            result.push_back(event.string.pchz.get());
        return result;
    }
    bool PrepareNativeDialogAudio(DIALOG* dialog) {
        if(dialog->execution!=DialogExecution::Gameplay ||
            (!cane::coop::nativeCompetitionTick() && !dialog->nativeAudioTicket))return true;
        if(!dialog->nativeAudioTicket) {
            const auto descriptors=DialogVagDescriptors(dialog);
            if(PreparedVagAvailable(descriptors))return true;
            if(nextNativeAudioTicket==UINT64_MAX)throw std::runtime_error("Native dialogue preparation ticket exhausted");
            dialog->nativeAudioTicket=++nextNativeAudioTicket;
            dialog->nativeAudioStarted=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            BeginVagPreparation(nativeAudioGeneration,dialog->nativeAudioTicket,descriptors);
        }
        const auto ready=PollVagPreparation(nativeAudioGeneration,dialog->nativeAudioTicket);
        if(!ready.active)throw std::runtime_error("Native dialogue audio preparation was interrupted");
        if(ready.failed)throw std::runtime_error(ready.error);
        if(!ready.ready && std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count()-
            dialog->nativeAudioStarted>20)
            throw std::runtime_error("Native dialogue preparation timed out; verify your extracted assets");
        return ready.ready;
    }
    void CancelNativeDialogAudio(DIALOG* dialog) {
        if(dialog->nativeAudioTicket && PollVagPreparation(nativeAudioGeneration,dialog->nativeAudioTicket).active)
            CancelVagPreparation();
        dialog->nativeAudioTicket=0;dialog->nativeAudioPending=false;dialog->nativeAudioStarted=0;
    }
#endif
    void SetDialogTvSpeaker(DIALOG* pdialog, TV* tv, SPEAKER* speaker)
    {
        if (FDialogCommitsGameplay(pdialog)) SetTvSpeaker(tv, speaker);
        else SetTvSpeakerPresentation(tv, speaker);
        // Shared portraits consume the host's already-replicated skeletal
        // pose. Personal replays retain their own animation timeline.
        tv->followSpeakerMotion = pdialog->execution == DialogExecution::Replica;
        if(tv->drawPresentation && tv->pspeakerDraw && tv->pspeakerDraw->psmaIdle &&
            IsmsFindSmOptional(tv->pspeakerDraw->psmaIdle->psm,OID(844))>=0)
            SetSmaGoal(tv->pspeakerDraw->psmaIdle,OID(844));
    }
    void SetDialogTvReplace(DIALOG* pdialog, TV* tv, ALO* replacement)
    {
        if (FDialogCommitsGameplay(pdialog)) SetTvReplace(tv, replacement);
        else SetTvReplacePresentation(tv, replacement);
    }
    void ReleaseDialogPresentationLetterboxes(DIALOG* pdialog)
    {
        while (pdialog->presentationLetterboxes)
        {
            --pdialog->presentationLetterboxes;
            ReleaseSwLetterbox(pdialog->psw);
        }
    }
}

void ConfigureDialogPresentation(DIALOG* target, const DIALOG* authored, DialogExecution execution)
{
    if (!target || !authored || target == authored || target->dialogs == DIALOGS_Playing ||
        target->presentationLetterboxes ||
        target->dleOid.pvPrev || target->dleOid.pvNext || target->dleChild.pvPrev || target->dleChild.pvNext ||
        (execution != DialogExecution::Replica && execution != DialogExecution::PersonalReplay) ||
        authored->cde < 0 || authored->cde > 127 || size_t(authored->cde) != authored->ade.size())
        throw std::runtime_error("Invalid detached dialogue presentation");

    target->pvtlo = authored->pvtlo;
    target->psw = authored->psw;
    target->paloRoot = authored->paloRoot ? authored->paloRoot : const_cast<DIALOG*>(authored);
    target->oid = authored->oid;
    target->dialogk = authored->dialogk;
    target->execution = execution;
    target->presentationSource = authored;
    target->nativeAudioTicket=0;target->nativeAudioPending=false;target->nativeAudioStarted=0;
    target->dialogs = DIALOGS_Enabled;
    target->tDialogs = g_clock.t;
    target->cde = authored->cde;
    target->ade = authored->ade;
    target->ideCur = -1;
    target->dp = {};
    target->oidPntAnchor = authored->oidPntAnchor;
    target->oidPntAnchorDefault = authored->oidPntAnchorDefault;
    target->fPlayed = authored->pfPlayed ? *authored->pfPlayed : authored->fPlayed;
    target->pfPlayed = &target->fPlayed;
    target->fNoSkip = authored->fNoSkip;
    target->fConfrontAudio = authored->fConfrontAudio;
    // No frame, callback queue, equivalence pointers, world-list links or live
    // animation state are copied into the presentation object.
    target->pframe.reset();
    target->pmqFirst.reset();
    target->cpfEquivalence = 0;
    std::fill(std::begin(target->apfEquivalence), std::end(target->apfEquivalence), nullptr);
    target->fDefault = target->fCrucial = 0;
}

void ApplyDialogPresentationEvent(DIALOG* target, int event)
{
    if (!target || target->execution != DialogExecution::Replica || target->dialogs != DIALOGS_Playing ||
        event < 0 || event >= target->cde || event != target->ideCur + 1)
        throw std::runtime_error("Out-of-order dialogue presentation event");
    target->ideCur = event;
    HandleDialogEvent(target, &target->ade[event]);
}

DIALOG* NewDialog()
{
	return NewWorldObject<DIALOG>();
}

void InitDialog(DIALOG* pdialog)
{
	InitAlo(pdialog);
	pdialog->execution = DialogExecution::Gameplay;
	pdialog->presentationLetterboxes = 0;
	pdialog->presentationSource = nullptr;

	pdialog->oidPntAnchor = OID_Nil;
	pdialog->fHidden = 1;
	pdialog->oidPntAnchorDefault = OID_Nil;
}

void* GetDialogDialogs(DIALOG* pdialog)
{
	return &pdialog->dialogs;
}

void* GetDialogOidPntAnchorDefault(DIALOG* pdialog)
{
	return &pdialog->oidPntAnchorDefault;
}

void SetDialogOidPntAnchorDefault(DIALOG* pdialog, int oidPntAnchorDefault)
{
	pdialog->oidPntAnchorDefault = oidPntAnchorDefault;
}

void* GetDialogFDefault(DIALOG* pdialog)
{
	return &pdialog->fDefault;
}

void SetDialogFDefault(DIALOG* pdialog, int fDefault)
{
	pdialog->fDefault = fDefault;
}

void* GetDialogFCrucial(DIALOG* pdialog)
{
	return &pdialog->fCrucial;
}

void SetDialogFCrucial(DIALOG* pdialog, int fCrucial)
{
	pdialog->fCrucial = fCrucial;
}

void* GetDialogFNoSkip(DIALOG* pdialog)
{
	return &pdialog->fNoSkip;
}

void SetDialogFNoSkip(DIALOG* pdialog, int fNoSkip)
{
	pdialog->fNoSkip = fNoSkip;
}

void* GetDialogOidPntAnchor(DIALOG* pdialog)
{
	return &pdialog->oidPntAnchor;
}

void SetDialogOidPntAnchor(DIALOG* pdialog, int oidPntAnchor)
{
	pdialog->oidPntAnchor = (OID)oidPntAnchor;
}

void* GetDialogFConfrontAudio(DIALOG* pdialog)
{
	return &pdialog->fConfrontAudio;
}

void SetDialogFConfrontAudio(DIALOG* pdialog, int fConfrontAudio)
{
	pdialog->fConfrontAudio = fConfrontAudio;
}

int GetDialogSize()
{
	return sizeof(DIALOG);
}

void LoadDialogFromBrx(DIALOG* pdialog, CBinaryInputStream* pbis)
{
	LoadAloFromBrx(pdialog, pbis);
	LoadDialogEventsFromBrx(pdialog, pbis, &pdialog->cde, pdialog->ade);
}

void CloneDialog(DIALOG* pdialog, DIALOG* pdialogBase)
{
    CloneAlo(pdialog, pdialogBase);
    pdialog->execution = DialogExecution::Gameplay;
    pdialog->presentationLetterboxes = 0;
    pdialog->presentationSource = nullptr;
    pdialog->nativeAudioTicket=0;pdialog->nativeAudioPending=false;pdialog->nativeAudioStarted=0;

    pdialog->dialogk = pdialogBase->dialogk;
    pdialog->dialogs = pdialogBase->dialogs;
    pdialog->tDialogs = pdialogBase->tDialogs;

    pdialog->cde = pdialogBase->cde;
    pdialog->ade = pdialogBase->ade;

    pdialog->ideCur = pdialogBase->ideCur;
    pdialog->dp = pdialogBase->dp;
    pdialog->oidPntAnchor = pdialogBase->oidPntAnchor;
    pdialog->pfPlayed = pdialogBase->pfPlayed;
    pdialog->fPlayed = pdialogBase->fPlayed;

    pdialog->cpfEquivalence = pdialogBase->cpfEquivalence;
    for (int i = 0; i < 4; ++i)
		pdialog->apfEquivalence[i] = pdialogBase->apfEquivalence[i];

    pdialog->fDefault = pdialogBase->fDefault;
    pdialog->fCrucial = pdialogBase->fCrucial;
    pdialog->oidPntAnchorDefault = pdialogBase->oidPntAnchorDefault;
    pdialog->fNoSkip = pdialogBase->fNoSkip;
    pdialog->fConfrontAudio = pdialogBase->fConfrontAudio;
}

void LoadDialogEventsFromBrx(DIALOG* pdialog, CBinaryInputStream* pbis, int* pcde, std::vector<DE>& ade)
{
	*pcde = pbis->S8Read();
	if (*pcde < 0 || *pcde > 127)
		throw std::runtime_error("invalid PCBRX dialog event count");

	ade.clear();
	ade.resize(*pcde);

	for (int ide = 0; ide < *pcde; ide++) 
	{
		DE* pde = &ade[ide];

		pde->dek = static_cast<DEK>(pbis->S8Read());

		switch (pde->dek) 
		{
			case DEK_PreloadVag:
			case DEK_ShowMovie:
			pde->string.pchz = pbis->ReadFixedString32();
			break;

			case DEK_SpeakerLeft:
			case DEK_SpeakerRight:
			pde->speaker.oid = static_cast<OID>(pbis->S16Read());
			pde->speaker.oidReplace = static_cast<OID>(pbis->S16Read());
			break;

			case DEK_Talk:
			pde->talk.uZoom = pbis->F32Read();
			pde->talk.dtPause = pbis->F32Read();
			pde->talk.fUser = pbis->U8Read();
			pde->talk.dpk = static_cast<DPK>(pbis->U8Read());
			pde->talk.oidSpeaker = static_cast<OID>(pbis->S16Read());
			pde->talk.oidLipsAseg = static_cast<OID>(pbis->S16Read());
			pde->talk.oidFocus = static_cast<OID>(pbis->S16Read());
			pde->talk.oidPntAnchor = static_cast<OID>(pbis->S16Read());
			pde->talk.pchzText = pbis->ReadStringAlloc();
			break;

			case DEK_CallSplice:
			pde->splice.oidLabel = static_cast<OID>(pbis->S16Read());
			break;

			case DEK_ShowLetterbox:
			case DEK_HideLetterbox:
			break;

			default:
			throw std::runtime_error("unsupported PCBRX dialog event type");
		}
	}
}

void PostDialog(DIALOG* pdialog)
{
	PostAloLoad(pdialog);

	if (pdialog->oidPntAnchor == OID_Nil)
		pdialog->oidPntAnchor = pdialog->oid;

	pdialog->pfPlayed = PfLookupDialog(g_plsCur, pdialog->oidPntAnchor);

	if (pdialog->pfPlayed == nullptr)
		pdialog->pfPlayed = &pdialog->fPlayed;

}

void SetDialogInstruct(DIALOG* pdialog)
{
	pdialog->dialogk = DIALOGK_Instruct;
}

void SetDialogConfront(DIALOG* dialog)
{
	dialog->dialogk = DIALOGK_Confront;
}

void GetDialogPlayed(DIALOG* pdialog, int* pfPlayed)
{
	*pfPlayed = *pdialog->pfPlayed;
}

void SetDialogPlayed(DIALOG* pdialog, int fPlayed)
{
	if (FDialogCommitsGameplay(pdialog))
	*pdialog->pfPlayed = fPlayed;
}

void SetDialogDialogs(DIALOG* pdialog, DIALOGS dialogs)
{
	DIALOGS dialogsPrev = pdialog->dialogs;

	if (dialogs == dialogsPrev)
		return;
#ifdef CANE_MULTIPLAYER
    if(dialogs==DIALOGS_Playing && !PrepareNativeDialogAudio(pdialog)) {
        pdialog->nativeAudioPending=true;
        return;
    }
    if(dialogs!=DIALOGS_Playing)CancelNativeDialogAudio(pdialog);
    pdialog->nativeAudioPending=false;
#endif

	// Clean up the previous state.
	if (dialogsPrev == DIALOGS_Playing)
	{
		if (FDialogCommitsGameplay(pdialog))
		*pdialog->pfPlayed = 1;

		StopVag();
		EndDialogAudioDuck();
		if (FDialogCommitsGameplay(pdialog))
		HandleLoSpliceEvent(pdialog, 21, 0, nullptr);
		ReleaseDialogPresentationLetterboxes(pdialog);

		if (pdialog->dialogk == DIALOGK_Confront)
		{
			RevokeCmPolicy(g_pcm, 15, CPP_LookAround, &g_pcm->cplook, nullptr, nullptr);
			if (FDialogCommitsGameplay(pdialog))
			DecrementSwHandsOff(g_psw);
		}

		LookkPopCplook(&g_pcm->cplook);

		if ((pdialog->dp.grfdp & 16u) != 0 && pdialog->dp.pasegaLipsync != nullptr)
			RetractAsega(pdialog->dp.pasegaLipsync);

		if (pdialog->dialogk == DIALOGK_Confront && pdialog->fConfrontAudio)
		{
			SetMvgkRvol(1.0f, 9, 0);
			SetMvgkRvol(1.0f, 9, 1);
		}
	}
	else if (dialogsPrev == DIALOGS_Triggered)
	{
		if (FDialogCommitsGameplay(pdialog) && pdialog->dialogk != DIALOGK_Instruct)
			--g_cdialogTriggered;
	}
	else if (dialogsPrev == DIALOGS_Calling)
	{
		if (g_binoc.pdialogPlaying == pdialog)
		{
		g_binoc.pdialogPlaying = nullptr;
		SetBinocBinocs(&g_binoc, BINOCS_None);
	}
	}
	else if (dialogsPrev == DIALOGS_UnableToCall)
	{
		if (FDialogCommitsGameplay(pdialog) && g_call.pdialogTriggered == pdialog)
			g_call.pdialogTriggered = nullptr;
	}

	// Initialize the new state.
	if (dialogs == DIALOGS_Playing)
	{
		pdialog->ideCur = -1;
		pdialog->dp.grfdp = 0;
		BeginDialogAudioDuck();

		if (pdialog->dialogk == DIALOGK_Confront)
		{
			PushCplookLookk(&g_pcm->cplook, LOOKK_Confront);
			SetCmPolicy(g_pcm, CPP_LookAround, &g_pcm->cplook, nullptr, nullptr);
			if (FDialogCommitsGameplay(pdialog))
			IncrementSwHandsOff(g_psw);
			SetBinocLookat(&g_binoc, nullptr);

			if (pdialog->fConfrontAudio)
			{
				SetMvgkRvol(0.6f, 9, 0);
				SetMvgkRvol(0.6f, 9, 1);
			}
		}
		else
		{
			PushCplookLookk(&g_pcm->cplook, LOOKK_Dialog);

			if (pdialog->dialogk == DIALOGK_Binoc)
			{
				if (pdialog->oidPntAnchorDefault == OID_Nil)
					g_pcm->cplook.ppntAnchor = nullptr;
				else
					g_pcm->cplook.ppntAnchor = static_cast<PNT*>(PloFindSwNearest(pdialog->psw, (OID)pdialog->oidPntAnchorDefault, nullptr));

			}
		}
	}
	else if (dialogs == DIALOGS_Triggered)
	{
		if (FDialogCommitsGameplay(pdialog) && pdialog->dialogk != DIALOGK_Instruct)
			++g_cdialogTriggered;
	}
	else if (dialogs == DIALOGS_Calling)
	{
		SetDialogTvSpeaker(pdialog, &g_tvLeft, nullptr);
		SetDialogTvReplace(pdialog, &g_tvLeft, nullptr);
		SetDialogTvSpeaker(pdialog, &g_tvRight, nullptr);
		SetDialogTvReplace(pdialog, &g_tvRight, nullptr);
	}
	else if (dialogs == DIALOGS_UnableToCall)
	{
		if (FDialogCommitsGameplay(pdialog) && g_call.pdialogTriggered != nullptr)
			SetDialogDialogs(g_call.pdialogTriggered, DIALOGS_Enabled);

		if (FDialogCommitsGameplay(pdialog))
		g_call.pdialogTriggered = pdialog;
	}

	pdialog->dialogs = dialogs;
	pdialog->tDialogs = g_clock.t;
}

void HandleDialogMessage(DIALOG* pdialog, MSGID msgid, void* pv)
{
    HandleAloMessage(pdialog, msgid, pv);

    if ((msgid == MSGID_asega_retracted) && (pv == (pdialog->dp).pasegaLipsync)) 
        (pdialog->dp).pasegaLipsync = nullptr;
}

bool FPauseDialog(DIALOG* pdialog)
{
	// Replicas advance only when a validated host event is delivered. Local
	// audio/text completion and controller edges cannot advance shared scripts.
	if (pdialog->execution == DialogExecution::Replica)
		return true;
	constexpr uint32_t DPF_Ambient = 1u << 0;
	constexpr uint32_t DPF_SpeakerLeft = 1u << 1;
	constexpr uint32_t DPF_SpeakerRight = 1u << 2;
	constexpr uint32_t DPF_Vag = 1u << 3;
	constexpr uint32_t DPF_Lipsync = 1u << 4;
	constexpr uint32_t DPF_BinocAnimation = 1u << 5;
	constexpr uint32_t DPF_CameraZoom = 1u << 6;
	constexpr uint32_t DPF_MinimumTime = 1u << 7;
	constexpr uint32_t DPF_PlayerInput = 1u << 8;

	uint32_t grfdp = pdialog->dp.grfdp;

	DE* pdeNext = nullptr;

	if (pdialog->ideCur + 1 < pdialog->cde)
		pdeNext = &pdialog->ade[pdialog->ideCur + 1];

	if ((grfdp & DPF_SpeakerLeft) != 0)
	{
		if (pdeNext != nullptr && pdeNext->dek == DEK_SpeakerRight && grfdp == DPF_SpeakerLeft)
			return false;

		if (g_tvLeft.pspeaker == pdialog->dp.pspeakerLeft && g_tvLeft.tvgs == TVGS_Open)
			grfdp &= ~DPF_SpeakerLeft;
	}

	if ((grfdp & DPF_SpeakerRight) != 0)
	{
		if (pdeNext != nullptr && pdeNext->dek == DEK_SpeakerLeft && grfdp == DPF_SpeakerRight)
			return false;

		if (g_tvRight.pspeaker == pdialog->dp.pspeakerRight && g_tvRight.tvgs == TVGS_Open)
			grfdp &= ~DPF_SpeakerRight;
	}

	if ((grfdp & DPF_Ambient) != 0 && !FPauseForVag())
		grfdp &= ~DPF_Ambient;

	if ((grfdp & DPF_Vag) != 0 && !FVagPlaying())
		grfdp &= ~DPF_Vag;

	if ((grfdp & DPF_Lipsync) != 0 && pdialog->dp.pasegaLipsync == nullptr)
		grfdp &= ~DPF_Lipsync;

	if ((grfdp & DPF_BinocAnimation) != 0 && FDoneBinocAchz(&g_binoc))
		grfdp &= ~DPF_BinocAnimation;

	if ((grfdp & DPF_CameraZoom) != 0 && g_pcm->cplook.uZoom == g_binoc.uZoom)
		grfdp &= ~DPF_CameraZoom;

	if ((grfdp & DPF_MinimumTime) != 0 && g_clock.t >= pdialog->dp.tPauseMin)
		grfdp &= ~DPF_MinimumTime;

	g_binoc.chPause = '\0';

	if (grfdp == DPF_PlayerInput)
	{
#ifdef CANE_MULTIPLAYER
		if (const auto accepted = cane::coop::onlineDialoguePrompt(pdialog))
		{
			if (*accepted) grfdp = 0;
			else if (pdialog->dp.dpk >= DPK_None && pdialog->dp.dpk < DPK_Max)
				g_binoc.chPause = s_mpdpkchPause[pdialog->dp.dpk];
			pdialog->dp.grfdp = grfdp;
			return grfdp != 0;
		}
#endif
		JOY* pjoy = (g_grfjoyt & 4u) != 0 ? &g_joy : &g_joyZero;
		DPK dpk = pdialog->dp.dpk;
		bool fInputReceived = false;
		auto FPressedForDialog = [pjoy](JOY_BUTTON button)
		{
			// Dialog prompts use the raw button edge. Gameplay may mark the same
			// edge handled before UpdateDialog runs (for example, Square firing a
			// projectile), but retail still lets that edge satisfy the prompt.
			return pjoy->current[button] && !pjoy->previous[button];
		};

		switch (dpk)
		{
		case DPK_None:
		case DPK_X:
			fInputReceived = FPressedForDialog(BTN_CROSS);
			break;

		case DPK_Square:
			fInputReceived = FPressedForDialog(BTN_SQUARE);
			break;

		case DPK_Circle:
			fInputReceived = FPressedForDialog(BTN_CIRCLE);
			break;

		case DPK_Triangle:
			fInputReceived = FPressedForDialog(BTN_TRIANGLE);
			break;

		case DPK_L1:
			fInputReceived = FPressedForDialog(BTN_L1);
			break;

		case DPK_L2:
			fInputReceived = FPressedForDialog(BTN_L2);
			break;

		case DPK_R1:
			fInputReceived = FPressedForDialog(BTN_R1);
			break;

		case DPK_R2:
			fInputReceived = FPressedForDialog(BTN_R2);
			break;

		case DPK_JoyLeft:
			fInputReceived = pjoy->uDeflect > 0.8f;
			break;

		case DPK_JoyRight:
			fInputReceived = pjoy->uDeflect2 > 0.8f;
			break;

		case DPK_JoyLeftX:
			fInputReceived = std::abs(pjoy->x) > 0.8f;
			break;

		case DPK_JoyLeftY:
			fInputReceived = std::abs(pjoy->y) > 0.8f;
			break;

		case DPK_DoubleJump:
			fInputReceived = g_pjt != nullptr && g_pjt->jts == JTS_Jump && g_pjt->jtbs == JTBS_Jump_Boost;
			break;

		case DPK_VaultOpen:
			fInputReceived = g_plsCur != nullptr && (g_plsCur->grfls & 4u) != 0;
			break;

		default:
			break;
		}

		if (fInputReceived)
			grfdp = 0;
		else if (dpk >= DPK_None && dpk < DPK_Max)
			g_binoc.chPause = s_mpdpkchPause[dpk];

	}

	pdialog->dp.grfdp = grfdp;
	return grfdp != 0;
}

void FinishDialogEvents(DIALOG* pdialog)
{
	if (pdialog->dialogs == DIALOGS_Calling)
		return;
	if (!FDialogCommitsGameplay(pdialog))
	{
		pdialog->ideCur = pdialog->cde;
		ReleaseDialogPresentationLetterboxes(pdialog);
		return;
	}

	++pdialog->ideCur;

	while (pdialog->ideCur < pdialog->cde)
	{
		DE& de = pdialog->ade[pdialog->ideCur];

		switch (de.dek)
		{
			case DEK_CallSplice:
			{
				void* apv[4]{};
				apv[0] = &de.splice.oidLabel;
				HandleLoSpliceEvent(pdialog, 16, 1, apv);
				break;
			}

			case DEK_ShowLetterbox:
				AcquireSwLetterbox(pdialog->psw);
				break;

			case DEK_HideLetterbox:
				ReleaseSwLetterbox(pdialog->psw);
				break;

			default:
				break;
		}

		++pdialog->ideCur;
	}

	if (pdialog->dialogk == DIALOGK_Confront)
		PopUiActiveBlot(&g_ui);
}

bool FDialogSkipProtected(const DIALOG* pdialog)
{
	// The vault combination dialog is gameplay-critical: it is the only place
	// Bentley tells the player the three-digit code. Protect this exact dialog
	// rather than disabling skipping for all vault-related conversations.
	return pdialog != nullptr && g_psw != nullptr && g_psw->pvault != nullptr &&
		g_psw->pvault->pdialogCombo == pdialog;
}

void SkipDialogVoiceLine(DIALOG* pdialog)
{
	if (pdialog == nullptr || pdialog->dialogs != DIALOGS_Playing)
		return;

	// End only the currently active talk event. Clearing its pause mask lets
	// the normal event walker perform every transition between this line and
	// the next one without marking the entire dialog complete.
	StopVag();

	if (pdialog->dp.pasegaLipsync != nullptr)
	{
		RetractAsega(pdialog->dp.pasegaLipsync);
		pdialog->dp.pasegaLipsync = nullptr;
	}

	pdialog->dp.grfdp = 0;
	HandleDialogEvents(pdialog);
}

void HandleDialogEvents(DIALOG* pdialog)
{
#ifdef CANE_MULTIPLAYER
    if(!PrepareNativeDialogAudio(pdialog))return;
#endif
	if (pdialog->ideCur >= pdialog->cde)
		return;

	while (!FPauseDialog(pdialog))
	{
		if (pdialog->dp.pasegaLipsync != nullptr)
		{
			RetractAsega(pdialog->dp.pasegaLipsync);
			pdialog->dp.pasegaLipsync = nullptr;
		}

		++pdialog->ideCur;

		if (pdialog->ideCur >= pdialog->cde)
		{
			FinishDialogEvents(pdialog);
			return;
		}

		HandleDialogEvent(pdialog, &pdialog->ade[pdialog->ideCur]);
	}
}

void StartDialog(DIALOG* pdialog, PO* ppo)
{
#ifdef CANE_MULTIPLAYER
	if (cane::coop::startOnlineDialogue(pdialog, ppo)) return;
#endif
	if (ppo == nullptr)
	{
		g_binoc.pdialogPlaying = pdialog;
		PushUiActiveBlot(&g_ui, &g_binoc);
	}
	else
		ppo->pvtpo->pfnPlayPoDialog(ppo, pdialog);
}

bool FDialogRunning(DIALOG* pdialog)
{
	if (!pdialog) return false;
#ifdef CANE_MULTIPLAYER
	if (cane::coop::onlineDialogueBusy(pdialog)) return true;
#endif
	return pdialog->dialogs == DIALOGS_Playing;
}

void TriggerDialog(DIALOG* pdialog)
{
	if (g_note.mtsState >= MTSSTATE_Active ||
		g_note.fCommentaryPromptActive ||
		FPlayingCommentaryAudio() ||
		g_wipe.wipes == WIPES_WipingOut ||
		pdialog == g_binoc.pdialogPlaying ||
		(*pdialog->pfPlayed && pdialog->dialogk == DIALOGK_Confront))
		return;

	DIALOGS dialogs = DIALOGS_Triggered;

	if (*pdialog->pfPlayed)
	{
		if (pdialog->dialogk == DIALOGK_Confront)
			return;

		dialogs = DIALOGS_UnableToCall;
	}
	else
	{
		// The dialog is unavailable if any equivalent dialog was already played.
		for (int i = 0; i < pdialog->cpfEquivalence; ++i)
		{
			if (*pdialog->apfEquivalence[i])
			{
				dialogs = DIALOGS_UnableToCall;
				break;
			}
		}
	}

#ifdef CANE_MULTIPLAYER
	if (cane::coop::triggerOnlineDialogue(pdialog)) return;
#endif
	SetDialogDialogs(pdialog, dialogs);

}

void UntriggerDialog(DIALOG* pdialog)
{
#ifdef CANE_MULTIPLAYER
	cane::coop::untriggerOnlineDialogue(pdialog);
#endif
	if ((pdialog->dialogs != DIALOGS_Triggered) && (pdialog->dialogs != DIALOGS_Playing))
		SetDialogDialogs(pdialog, DIALOGS_Enabled);
}

void AddDialogEquivalence(DIALOG* pdialog, int wid, int oid)
{
	if (pdialog->cpfEquivalence >= 4)
		return;

	LS* pls = PlsFromWorldLevelKey(wid);

	if (pls == nullptr)
		return;

	int* pfEquivalent = PfLookupDialog(pls, oid);

	if (pfEquivalent == nullptr)
		return;

	pdialog->apfEquivalence[pdialog->cpfEquivalence] = pfEquivalent;
	++pdialog->cpfEquivalence;
}

void UpdateDialog(DIALOG* pdialog, float dt)
{
#ifdef CANE_MULTIPLAYER
    if(pdialog->nativeAudioPending) {
        if(PrepareNativeDialogAudio(pdialog))SetDialogDialogs(pdialog,DIALOGS_Playing);
        return;
    }
#endif
	if (pdialog->execution != DialogExecution::Gameplay)
	{
		if (pdialog->execution == DialogExecution::PersonalReplay && pdialog->dialogs == DIALOGS_Playing)
			HandleDialogEvents(pdialog);
		return;
	}
	if (!FDialogCommitsGameplay(pdialog))
		return;
#ifdef CANE_MULTIPLAYER
	if (cane::coop::deferOnlineDialogue(pdialog)) return;
#endif
	UpdateAlo(pdialog, dt);

	DIALOGS dialogs = pdialog->dialogs;

	const bool fDialogBlocked =
		g_note.mtsState >= MTSSTATE_Active ||
		g_note.fCommentaryPromptActive ||
		FPlayingCommentaryAudio() ||
		g_wipe.wipes == WIPES_WipingOut;

	if (fDialogBlocked)
	{
		const bool fResetDialog =
			dialogs == DIALOGS_Triggered ||
			dialogs == DIALOGS_UnableToCall ||
			dialogs == DIALOGS_Unavailable;

		if (fResetDialog)
		{
			SetDialogDialogs(pdialog, DIALOGS_Enabled);
			return;
		}
	}

	DIAPI diapi{};
	PO* ppo = PpoCur();

#ifdef CANE_MULTIPLAYER
	if (!cane::coop::onlineDialogueAvailability(pdialog, &diapi))
#endif
	{
	const bool fCameraPolicyActive = FActiveCplcy(&g_pcm->cpman) != 0;
	if (fCameraPolicyActive)
	{
		diapi.fCallable = 0;
		diapi.fPlayable = 0;
	}
	else if (!ppo)
		diapi.fPlayable = 1;
	else
		ppo->pvtpo->pfnGetPoDiapi(ppo, pdialog, &diapi);
	}


	dialogs = pdialog->dialogs;

	switch (dialogs)
	{
		case DIALOGS_Enabled:
		{
			if (pdialog->fDefault && g_wipe.wipes == WIPES_Idle && diapi.fPlayable)
			{
				pdialog->fDefault = 0;
				TriggerDialog(pdialog);
				dialogs = pdialog->dialogs;
			}
			break;
		}

		case DIALOGS_Triggered:
		{
			if (!diapi.fPlayable)
			{
				if (g_clock.t - pdialog->tDialogs >= 5.0f)
					dialogs = DIALOGS_Enabled;

				break;
			}

			if (g_binoc.pdialogPlaying)
			{
				DIALOG* pdialogPlaying = g_binoc.pdialogPlaying;

				if (pdialogPlaying != pdialog && !pdialogPlaying->fCrucial && pdialogPlaying->dialogs == DIALOGS_Playing)
					FinishDialogEvents(pdialogPlaying);

				break;
			}

			StartDialog(pdialog, ppo);
			dialogs = pdialog->dialogs;
			break;
		}

		case DIALOGS_Playing:
		{
			const bool fSkipLinePressed = g_joy.IsPressed(BTN_L1);
			const bool fSkipDialogPressed = g_joy.IsPressed(BTN_R1);
			const bool fSkipPressed = fSkipLinePressed || fSkipDialogPressed;

			if (g_fSkipBinocDialogs &&
				g_binoc.pdialogPlaying == pdialog &&
				FDialogSkipProtected(pdialog) && fSkipPressed)
			{
				if (fSkipLinePressed)
					g_joy.SetHandled(BTN_L1);
				if (fSkipDialogPressed)
					g_joy.SetHandled(BTN_R1);
				break;
			}

			if (g_fSkipBinocDialogs &&
#ifdef CANE_MULTIPLAYER
				!cane::coop::onlineEngineActive() &&
#endif
				g_binoc.pdialogPlaying == pdialog &&
				pdialog->fNoSkip == 0 &&
				!FDialogSkipProtected(pdialog) &&
				fSkipPressed)
			{
				if (fSkipLinePressed)
				{
					g_joy.SetHandled(BTN_L1);
					SkipDialogVoiceLine(pdialog);
				}
				else
				{
					g_joy.SetHandled(BTN_R1);
					FinishDialogEvents(pdialog);
				}

				dialogs = pdialog->dialogs;
				break;
			}

			const bool fEventsRemaining = pdialog->ideCur < pdialog->cde;
			const bool fWipingOut = g_wipe.wipes == WIPES_WipingOut;

			if (pdialog->dialogk != DIALOGK_Confront && (!fEventsRemaining || fWipingOut))
			{
				PopUiActiveBlot(&g_ui);
				dialogs = pdialog->dialogs;
			}

			break;
		}

		case DIALOGS_Calling:
		{
			if (g_tvLeft.blots == BLOTS_Hidden && g_tvRight.blots == BLOTS_Hidden)
				dialogs = DIALOGS_Enabled;

			break;
		}

		case DIALOGS_UnableToCall:
		{
			if (diapi.fCallable)
			{
				if (g_clock.t - pdialog->tDialogs >= 5.0f)
					dialogs = DIALOGS_Enabled;
			}
			else
				dialogs = DIALOGS_Unavailable;

			break;
		}

		case DIALOGS_Unavailable:
		{
			if (!diapi.fCallable)
			{
				if (g_clock.t - pdialog->tDialogs >= 5.0f)
					dialogs = DIALOGS_Enabled;
			}
			else
				dialogs = DIALOGS_UnableToCall;

			break;
		}

		default:
		break;
	}

	SetDialogDialogs(pdialog, dialogs);

	if (pdialog->dialogs == DIALOGS_Playing)
		HandleDialogEvents(pdialog);
}

void HandleDialogEvent(DIALOG* pdialog, DE* pde)
{
	DP& dp = pdialog->dp;
	LO* ploRoot = pdialog->paloRoot ? static_cast<LO*>(pdialog->paloRoot) : static_cast<LO*>(pdialog);

	switch (pde->dek)
	{
		case DEK_PreloadVag:
		{
			if (pdialog->execution != DialogExecution::Replica || pdialog->presentationAudioEnabled)
				PreloadVagFileName(pde->string.pchz.get(), pdialog->presentationAudioOffset);
			dp.grfdp |= GRFDP_VagPreloaded;
			break;
		}

		case DEK_SpeakerLeft:
		case DEK_SpeakerRight:
		{
			SPEAKER* pspeaker = nullptr;
			ALO* paloReplace = nullptr;

			if (pde->speaker.oid != OID_Nil)
				pspeaker = static_cast<SPEAKER*>(PloFindSwObject(pdialog->psw, 260, pde->speaker.oid, ploRoot));

			if (pde->speaker.oidReplace != OID_Nil)
				paloReplace = static_cast<ALO*>(PloFindSwObject(pdialog->psw, 260, pde->speaker.oidReplace, ploRoot));

			if (FDialogCommitsGameplay(pdialog) && pspeaker && pspeaker->psmaIdle)
				SetSmaGoal(pspeaker->psmaIdle, static_cast<OID>(844));

			if (pde->dek == DEK_SpeakerLeft)
			{
				SetDialogTvSpeaker(pdialog, &g_tvLeft, pspeaker);
				SetDialogTvReplace(pdialog, &g_tvLeft, paloReplace);

				dp.pspeakerLeft = pspeaker;

				if (pspeaker)
					dp.grfdp |= GRFDP_SpeakerLeft;

			}
			else
			{
				SetDialogTvSpeaker(pdialog, &g_tvRight, pspeaker);
				SetDialogTvReplace(pdialog, &g_tvRight, paloReplace);

				dp.pspeakerRight = pspeaker;

				if (pspeaker)
					dp.grfdp |= GRFDP_SpeakerRight;

			}

			break;
		}

		case DEK_Talk:
		{
			auto& talk = pde->talk;
			SPEAKER* pspeaker = nullptr;

			if (dp.pspeakerLeft && FMatchesLoName(static_cast<LO*>(dp.pspeakerLeft), talk.oidSpeaker))
			{
				pspeaker = dp.pspeakerLeft;
				SetTvTvs(&g_tvLeft, TVS_Talk);
				SetTvTvs(&g_tvRight, TVS_Listen);
			}
			else if (dp.pspeakerRight && FMatchesLoName(static_cast<LO*>(dp.pspeakerRight), talk.oidSpeaker))
			{
				pspeaker = dp.pspeakerRight;
				SetTvTvs(&g_tvRight, TVS_Talk);
				SetTvTvs(&g_tvLeft, TVS_Listen);
			}

			ASEG* pasegLipsync = nullptr;

			if (talk.oidLipsAseg == OID_Nil)
			{
				if (pspeaker)
					pasegLipsync = static_cast<ASEG*>(PloFindSwObject(pdialog->psw, 1, static_cast<OID>(1354), static_cast<LO*>(pspeaker)));
			}
			else
			{
				auto* context = pdialog->presentationSource ? const_cast<DIALOG*>(pdialog->presentationSource) : pdialog;
				pasegLipsync = static_cast<ASEG*>(PloFindSwObject(pdialog->psw, 2, talk.oidLipsAseg, context));
				dp.grfdp |= GRFDP_ExplicitLipsync;
			}

			// Presentation must not attach a local animation/callback lifetime
			// to a replicated gameplay actor. Speaker draw instances are separate.
			if (pasegLipsync && pspeaker)
			{
                SPEAKER* drawSpeaker=pspeaker;
                if (!FDialogCommitsGameplay(pdialog)) {
                    TV* tv=dp.pspeakerLeft==pspeaker ? &g_tvLeft : &g_tvRight;
                    drawSpeaker=tv->drawPresentation ? tv->pspeakerDraw : nullptr;
                }
                if (drawSpeaker)
				    ApplyAseg(pasegLipsync, drawSpeaker, 0.0f, 1.0f, 1, &dp.pasegaLipsync);
                if (dp.pasegaLipsync) SubscribeAsegaObject(dp.pasegaLipsync, static_cast<LO*>(pdialog));
			}

			char* pchzText = talk.pchzText.get();

			if (pchzText && pchzText[0] != '\0')
			{
				g_binoc.pvtblot->pfnSetBlotAchzDraw(&g_binoc, pchzText);
				g_binoc.rgbaText = pspeaker
					? pspeaker->rgbaText
					: glm::vec4(1.0f, 1.0f, 1.0f, 128.0f / 255.0f);

				float dtText = talk.dtPause;

				if (pasegLipsync && talk.oidLipsAseg != OID_Nil)
					dtText = pasegLipsync->tMax;

				g_binoc.svch = dtText > 0.0f
					? static_cast<float>(Utf8CharacterCount(pchzText) + 10) / dtText
					: 15.0f;
				dp.grfdp |= GRFDP_Text;
			}

			if (talk.uZoom >= 0.0f)
			{
				SetBinocZoom(&g_binoc, talk.uZoom + 1.0f);
				dp.grfdp |= GRFDP_Zoom;
			}

			if (talk.dtPause >= 0.0f)
			{
				dp.tPauseMin = g_clock.t + talk.dtPause;
				dp.grfdp |= GRFDP_Pause;
			}

			if (talk.oidFocus != OID_Nil)
			{
				ALO* paloFocus = static_cast<ALO*>(PloFindSwObject(pdialog->psw, 260, talk.oidFocus, ploRoot));
				SetBinocLookat(&g_binoc, paloFocus);
			}

			OID oidAnchor = talk.oidPntAnchor;

			if (oidAnchor == OID_Nil)
				oidAnchor = static_cast<OID>(pdialog->oidPntAnchorDefault);

			if (oidAnchor != OID_Nil)
				g_pcm->cplook.ppntAnchor = static_cast<PNT*>(PloFindSwNearest(pdialog->psw, oidAnchor, nullptr));
			else
				g_pcm->cplook.ppntAnchor = nullptr;

			if (talk.fUser)
			{
				dp.dpk = talk.dpk;
				dp.grfdp |= GRFDP_UserInput;
			}

			dp.grfdp |= GRFDP_Talk;
			break;
		}

		case DEK_CallSplice:
		{
			if (!FDialogCommitsGameplay(pdialog))
				break;
			void* pvArg = &pde->splice;
			HandleLoSpliceEvent(pdialog, 16, 1, &pvArg);
			break;
		}

		case DEK_ShowLetterbox:
		{
			AcquireSwLetterbox(pdialog->psw);
			if (!FDialogCommitsGameplay(pdialog))
				++pdialog->presentationLetterboxes;
			break;
		}

		case DEK_HideLetterbox:
		{
			if (FDialogCommitsGameplay(pdialog))
			ReleaseSwLetterbox(pdialog->psw);
			else if (pdialog->presentationLetterboxes)
			{
				--pdialog->presentationLetterboxes;
				ReleaseSwLetterbox(pdialog->psw);
			}
			break;
		}

		case DEK_ShowMovie:
		{
			if (FDialogCommitsGameplay(pdialog))
				QueueCutsceneFileName(pde->string.pchz.get());
			break;
		}

		default:
		break;
	}
#ifdef CANE_MULTIPLAYER
	if (FDialogCommitsGameplay(pdialog) && pdialog->ideCur >= 0 && pdialog->ideCur < pdialog->cde &&
		pde == &pdialog->ade[pdialog->ideCur])
		cane::coop::recordOnlineDialogueCue(pdialog, pdialog->ideCur);
#endif
}

void DeleteDialog(DIALOG* pdialog)
{
	ReleaseWorldObject(pdialog);
}

int g_cdialogTriggered = 0;
