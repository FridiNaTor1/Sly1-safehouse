// SafeHouse builds only (CANE_SAFEHOUSE): more steps for the debug menu's test aid (SAFEHOUSE_DEBUGMENU, debugmenu.h),
// for scripted bug reproductions and regression runs. Nothing here runs unless a script names it.
//
//   tp=X/Y/Z        the player placed at a world position (as a warp point places it)
//   tpoid=OID       the player placed at the first object with that OID (+ 0 0 100), e.g. a vault's button
//   chk=N           the game's own warp to checkpoint N (1-based, the Teleport page's order)
//   rhythmauto=1    the rhythm minigame played by the keyboard's W, A, D and Space (rhythmicons.h ShRhythmTestAuto:
//                   through the smoke hooks' keys), each note's result logged ("rhythm: note ...")
//   clues           every clue bottle of the level collected
//   grfls=HEX       the level's progress flags in the save or'ed with HEX (2 key, 4 vault, 8 sprint; a warp to the
//                   same level then loads it so)
//   smash=N         clue bottle N (0 ...) broken as by the cane, the player placed at it
//   bottles         every clue bottle of the level taken as the player takes it (clues only counts them)
//   coin=N          N coins collected, one after the other, as when they reach the counter
//   vault           the level's vault opened, as by its combination
//   gsvault=HEX     the save's vault flags (GRFVAULT) or'ed with HEX
//   world=N         world N (0-5) complete, as by its boss's defeat
//   save=N          the running game saved into slot N (1-4)
//   reload=N        slot N read again from its file, as after a cloud save was downloaded into it
//   loadmenu        the Load Game menu opened (it shows every slot)
//   load=N          slot N loaded, as when it is chosen there
//   objs=CID        every object of a class (decimal CID) logged: oid, position, the class's own state
//   charm           a charm awarded (CreateSwCharm: it swirls towards the bracelet)
//   charmrace       ProjectCane #57: what a level door does to a swirling / sticking charm when it fires inside the
//                   object update: the player leaves the player list (the door's set-parent), then the charm's update
//                   and its transform as SolveSw runs them, then the player back
//   crfodk          Down Home Cooking's rooster respawn enabled now (as when the score passes its threshold)
//   crfodpair=D     from now on each new pair of live roosters is placed D apart, 600 from the player, side by side:
//                   chasing the player they converge and meet (with the player out of reach, e.g. noclip and up, they
//                   meet each other first); watch=crfod logs when each placed rooster is gone
//   fsp=N           power-up N (FSP: 2 slow motion, 4 fast, ...) given and selected
//   musictrace      the music sequencer's event trace on (sound.cpp: MusicDiagnostics/ in the installation folder)
//   mixtrace=1|0    the audio trace on / off (sound.cpp's eerie-audio trace: CameraDiagnostics/ beside the program, a
//                   line per frame with the reverb, volumes and (Windows) the final mix's peaks; Windows: turning it off
//                   writes the first 30 s of the final mix since it went on, before / after the output saturator, as
//                   eerie_audio_before_saturator.wav / eerie_audio_after_saturator.wav)
//   sfx=N           effect sound N as the level's bank has it: flags, limit, volume and its grains
//   watch=cam       each frame: the camera, its distance from the camera walls and the near plane's corners behind them
//   watch=snd       ten times a second: the effect sounds alive (AMBs), their voices, the loops among them, the sum of
//                   their volumes, and each sound's number with its instances / voices / volume; and each sound's
//                   life in game seconds when it is over (sndend); once for each sound that is wrong: a voice's gain over
//                   full scale (sndhot), a loop no one holds a handle of (sndlost: nothing could stop it), a
//                   sound that is neither a loop nor a repeated one still there after 5 seconds (sndlong)
//   watch=joy       the PS2 buttons the game sees held (1 << JOY_BUTTON, hexadecimal) and Sly's state, when they change
//   watch=NAME      a per-frame log line ("watch NAME ...") after each world update: vault, exit, charm, crfod (the
//                   Down Home Cooking roosters: alive, pairs touching / overlapping, a line a second; crfodnear: each
//                   frame a pair is near), mts, music (the
//                   sequencer paused, the UI state, the power-up clock rate, the music's pause volume and dialogue duck), gl (an OpenGL error left by the frame
//                   before; a count line every 600 frames), stick (the left stick as the game reads it and where the
//                   player is)
#include "testaid.h"
#include "rhythmicons.h"
#include "../gl.h"
#include "../alo.h"
#include "../button.h"
#include "../chkpnt.h"
#include "../clock.h"
#include "../cm.h"
#include "../cptn.h"
#include "../jt.h"
#include "../mark.h"
#include "../tn.h"
#include "../coin.h"
#include "../credit.h"
#include "../game.h"
#include "../po.h"
#include "../prompt.h"
#include "../pzo.h"
#include "../save.h"
#include "../sm.h"
#include "../sound.h"
#include "../ui.h"
#include "../so.h"
#include "../steppower.h"
#include "../stepguard.h"
#include "../crusher.h"
#include "../sw.h"
#include "../timer.h"
#include "../transition.h"
#include "../xform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
std::set<std::string> s_setWatch;

std::vector<LO*> AploOfCid(int cid)
{
	std::vector<LO*> a;
	if (g_psw == nullptr || cid < 0 || cid >= int(std::size(g_psw->aploCidHead))) return a;
	for (LO* plo = g_psw->aploCidHead[cid]; plo != nullptr; plo = plo->ploCidNext)
		a.push_back(plo);
	return a;
}

LO* PloOfOid(int oid)
{
	if (g_psw == nullptr) return nullptr;
	for (int cid = 0; cid < int(std::size(g_psw->aploCidHead)); ++cid)
		for (LO* plo = g_psw->aploCidHead[cid]; plo != nullptr; plo = plo->ploCidNext)
			if (plo->oid == oid) return plo;
	return nullptr;
}

void PlacePlayer(glm::vec3 pos)
{
	PO* ppo = g_psw != nullptr ? PpoCur() : nullptr;
	if (ppo == nullptr) { std::printf("test: no player to place\n"); return; }
	TranslateSoToPosSafe(ppo, &pos, &g_normalZ);
	ppo->pvtalo->pfnSetAloVelocityVec(ppo, &g_vecZero);
	CutCm(g_pcm);
	std::printf("test: player placed at %.0f %.0f %.0f\n", pos.x, pos.y, pos.z);
}

OID OidSmaCur(SMA* psma)
{
	OID oid = OID_Nil;
	if (psma != nullptr) GetSmaCur(psma, &oid);
	return oid;
}

OID OidSmaGoal(SMA* psma)
{
	OID oid = OID_Nil;
	if (psma != nullptr) GetSmaGoal(psma, &oid);
	return oid;
}

void LogObject(LO* plo)
{
	const ALO* palo = static_cast<const ALO*>(plo);
	std::printf("test: obj cid=%d oid=%d pos=%.0f %.0f %.0f", int(plo->pvtlo->cid), int(plo->oid),
	            palo->xf.posWorld.x, palo->xf.posWorld.y, palo->xf.posWorld.z);
	if (plo->pvtlo->cid == CID_EXIT)
	{
		const EXIT* pexit = static_cast<const EXIT*>(plo);
		std::printf(" exits=%d dtUnblock=%.2f followDefault=%d keyed=%d", int(pexit->exits), pexit->dtUnblock,
		            int(pexit->fFollowDefault), int(pexit->fKeyed));
	}
	else if (plo->pvtlo->cid == CID_VAULT)
	{
		const VAULT* pvault = static_cast<const VAULT*>(plo);
		std::printf(" combination=%d fVault=0x%X volbtn=%d", pvault->nCombination, unsigned(pvault->fVault),
		            pvault->pvolbtnGoad != nullptr ? int(pvault->pvolbtnGoad->oid) : -1);
	}
	std::printf("\n");
}
float s_dCrfodPair = -1.0f;

// FIsSoTouching, outside the solve too (a root with no contacts left has no contact list)
bool FTouching(SO* pso, SO* psoOther)
{
	const SO* psoRoot = static_cast<SO*>(pso->paloRoot);
	return psoRoot != nullptr && psoRoot->poxa != nullptr && FIsSoTouching(pso, psoOther);
}
}  // namespace

bool ShTestStep(const std::string& action, const std::string& arg)
{
	if (action == "tp")
	{
		glm::vec3 pos(0.0f);
		if (std::sscanf(arg.c_str(), "%f/%f/%f", &pos.x, &pos.y, &pos.z) == 3) PlacePlayer(pos);
	}
	else if (action == "tpoid")
	{
		LO* plo = PloOfOid(std::atoi(arg.c_str()));
		if (plo == nullptr) std::printf("test: no object %s\n", arg.c_str());
		else PlacePlayer(static_cast<ALO*>(plo)->xf.posWorld + glm::vec3(0.0f, 0.0f, 100.0f));
	}
	else if (action == "rhythmauto")
		ShRhythmTestAuto(arg != "0");
	else if (action == "chk")
	{
		int ichk = 0;
		const int ichkWant = std::atoi(arg.c_str());
		for (LO* plo : AploOfCid(CID_CHKPNT))
			if (++ichk == ichkWant && static_cast<CHKPNT*>(plo)->pwarp != nullptr)
			{
				TriggerWarp(static_cast<CHKPNT*>(plo)->pwarp);
				CutCm(g_pcm);
				std::printf("test: warped to checkpoint %d\n", ichk);
			}
	}
	else if (action == "clues")
	{
		if (g_psw != nullptr && g_psw->cclueAll > 0) CollectAllClues();
		std::printf("test: clues %d / %d\n", g_plsCur != nullptr ? g_plsCur->abitClue.m_cbitSet : -1,
		            g_psw != nullptr ? g_psw->cclueAll : -1);
	}
	else if (action == "grfls")
	{
		if (g_plsCur != nullptr) g_plsCur->grfls = static_cast<FLS>(g_plsCur->grfls | std::strtol(arg.c_str(), nullptr, 16));
		std::printf("test: grfls 0x%X\n", g_plsCur != nullptr ? unsigned(g_plsCur->grfls) : 0u);
	}
	else if (action == "bottles")
	{
		for (LO* plo : AploOfCid(CID_CLUE)) static_cast<CLUE*>(plo)->pvtsprize->pfnCollectSprize(static_cast<CLUE*>(plo));
	}
	else if (action == "smash")
	{
		const std::vector<LO*> aplo = AploOfCid(CID_CLUE);
		const int iclue = std::atoi(arg.c_str());
		if (iclue >= 0 && iclue < int(aplo.size()))
		{
			CLUE* pclue = static_cast<CLUE*>(aplo[static_cast<size_t>(iclue)]);
			PlacePlayer(pclue->xf.posWorld + glm::vec3(0.0f, 0.0f, 50.0f));
			BreakClue(pclue);
			std::printf("test: bottle %d of %d at %.0f %.0f %.0f f=%d\n", iclue, int(aplo.size()), pclue->xf.posWorld.x,
			            pclue->xf.posWorld.y, pclue->xf.posWorld.z, g_cframe);
		}
	}
	else if (action == "coin")
	{
		const std::vector<LO*> aplo = AploOfCid(CID_COIN);
		for (int i = std::atoi(arg.c_str()); i > 0 && !aplo.empty(); --i) OnCoinSmack(static_cast<COIN*>(aplo.front()));
		std::printf("test: coins %d (%d coin objects)\n", g_pgsCur->ccoin, int(aplo.size()));
	}
	else if (action == "vault")
	{
		if (g_psw != nullptr && g_psw->pvault != nullptr) OpenVault(g_psw->pvault);
		std::printf("test: vault flags 0x%X\n", unsigned(g_pgsCur->grfvault));
	}
	else if (action == "gsvault")
	{
		g_pgsCur->grfvault |= static_cast<uint32_t>(std::strtoul(arg.c_str(), nullptr, 16));
		std::printf("test: vault flags 0x%X, available 0x%X\n", unsigned(g_pgsCur->grfvault), unsigned(GetAvailableVaultFlags()));
	}
	else if (action == "world")
	{
		if (const int i = std::atoi(arg.c_str()); i >= 0 && i < GAMEWORLD_Max) SetWorldComplete(static_cast<GAMEWORLD>(i));
	}
	else if (action == "save" || action == "load" || action == "reload")
	{
		const int slot = std::atoi(arg.c_str()) - 1;
		if (slot < 0 || slot >= SAVE_SLOT_COUNT) return true;
		int fOk = 1;
		if (action == "reload")
			ShReloadSaveSlot(&g_saveData, slot);
		else
		{
			g_saveData.pgsCurrentSave = &g_saveData.saveData[slot];
			fOk = action == "save" ? SaveCurrentGameToDisk(&g_saveData) : LoadCurrentSave(&g_saveData);
			if (action == "load" && fOk) SetPrompt(&g_prompt, PRP_Basic, PRK_Nil), ReloadCurrentLevel();
		}
		std::printf("test: %s slot %d: %s\n", action.c_str(), slot + 1, fOk ? "done" : "failed");
	}
	else if (action == "loadmenu")
	{
		SetSaveManagerState(&g_saveData, SAVE_MENU_STATE_Selecting);
		SetPrompt(&g_prompt, PRP_Basic, PRK_MemcardChooseLoadSlot);
	}
	else if (action == "objs")
	{
		for (LO* plo : AploOfCid(std::atoi(arg.c_str()))) LogObject(plo);
	}
	else if (action == "charm")
	{
		if (g_psw != nullptr) CreateSwCharm(g_psw);
		std::printf("test: charm awarded\n");
	}
	else if (action == "charmrace")
	{
		const int ippo = g_ippoCur;
		SwitchToIppo(-1);
		for (LO* plo : AploOfCid(CID_CHARM))
		{
			DPRIZE* pdprize = static_cast<DPRIZE*>(plo);
			if (pdprize->dprizes != DPRIZES_Swirl && pdprize->dprizes != DPRIZES_Stick) continue;
			std::printf("test: charm %d in state %d with no player\n", int(plo->oid), int(pdprize->dprizes));
			std::fflush(stdout);
			ProjectDprizeTransform(pdprize, g_clock.dt, 0);
			UpdateDprize(pdprize, g_clock.dt);
			ProjectDprizeTransform(pdprize, g_clock.dt, 0);
			std::printf("test: charm %d survived, now in state %d\n", int(plo->oid), int(pdprize->dprizes));
		}
		SwitchToIppo(ippo);
	}
	else if (action == "watch")
		s_setWatch.insert(arg);
	else if (action == "sfx")
	{
		const int sfx = std::atoi(arg.c_str());
		const SND snd = g_mpsfxidsndbnk[sfx];
		const EFFECTBANK* pbank = static_cast<const EFFECTBANK*>(SbpEnsureBank(snd.ibnk));
		if (pbank == nullptr || snd.isnd < 0 || snd.isnd >= int(pbank->sounds.size())) return true;
		const EFFECTBANK::SOUND& sound = pbank->sounds[snd.isnd];
		std::printf("test: sfx %d bank %d sound %d flags=%X limit=%d volume=%d group=%d pan=%d\n", sfx, snd.ibnk, snd.isnd,
		            sound.flags, sound.instanceLimit, sound.volume, sound.volumeGroup, sound.pan);
		for (const EFFECTBANK::GRAIN& grain : sound.grains)
		{
			std::printf("test:   grain type=%u delay=%d", grain.type, grain.delay);
			if (grain.hasTone)
				std::printf(" priority=%d volume=%d note=%d+%d bend=%d/%d adsr=%04X/%04X flags=%X sample=%X-%X", grain.tone.priority,
				            grain.tone.volume, grain.tone.centerNote, grain.tone.centerFine, grain.tone.pitchBendLow,
				            grain.tone.pitchBendHigh, grain.tone.adsr1, grain.tone.adsr2, grain.tone.flags, grain.tone.sampleOffset,
				            grain.tone.sampleEndOffset);
			else
				std::printf(" data=%02X %02X %02X %02X %02X %02X %02X %02X", grain.data[0], grain.data[1], grain.data[2], grain.data[3],
				            grain.data[4], grain.data[5], grain.data[6], grain.data[7]);
			std::printf("\n");
		}
	}
	else if (action == "crfodk")
	{
		if (g_pcrfodkSpawner != nullptr)
		{
			g_pcrfodkSpawner->fThresholdReached = 1;
			g_pcrfodkSpawner->tRespawn = g_clock.t;
		}
	}
	else if (action == "crfodpair")
		s_dCrfodPair = static_cast<float>(std::atof(arg.c_str()));
	else if (action == "fsp")
	{
		const int fsp = std::atoi(arg.c_str());
		if (g_pgsCur != nullptr && g_psw != nullptr && fsp >= 0 && fsp < FSP_Max)
		{
			g_pgsCur->grfvault |= s_agrfvaultFsp[fsp];
			g_psw->grfvault |= s_agrfvaultFsp[fsp];
			SetFsp(static_cast<FSP>(fsp));
		}
	}
	else if (action == "musictrace")
		SetMusicDropoutTraceEnabled(true);
	else if (action == "mixtrace")
	{
		SetEerieAudioTraceEnabled(arg != "0");
		std::printf("test: mix trace %s\n", arg != "0" ? "on" : "off");
	}
	else
		return false;
	std::fflush(stdout);
	return true;
}

// The camera against the level's camera walls (SO::bspcCamera): its place and view, the centre of its collision sphere
// (the eye before it is moved back by the near clip), the nearest wall's distance from it, and how many of the near
// plane's four corners lie behind a wall seen from that centre (drawn: the plane of the picture; authored: the 4:3
// one at sNearClip). A corner behind a wall is a piece of the picture that looks past it.
static void WatchCamera()
{
	CM* pcm = g_pcm;
	if (pcm == nullptr || g_pjt == nullptr) return;
	const glm::vec3 posCenter = pcm->cptn.ptn != nullptr || pcm->ccpr > 0 ? pcm->cptn.posEyePrev : pcm->pos;
	std::vector<SO*> apso;
	glm::vec3 posMin = posCenter - glm::vec3(600.0f), posMax = posCenter + glm::vec3(600.0f);
	IntersectSwBoundingBox(g_psw, nullptr, &posMin, &posMax, nullptr, nullptr, apso);
	float gDistMin = 1e9f;
	int csbiAll = 0;
	for (SO* pso : apso)
	{
		if (pso == nullptr || pso->bspcCamera.absp.empty()) continue;
		SBI asbi[64];
		glm::vec3 pos = posCenter;
		const int csbi = CsbiIntersectSphereBsp(&pos, S_CmSquishEye, pso->bspcCamera.cbspFull, pso->bspcCamera.absp.data(), nullptr,
		                                        &pso->geomCameraWorld, 64, asbi);
		csbiAll += csbi;
		for (int i = 0; i < csbi; ++i) gDistMin = std::min(gDistMin, asbi[i].gDist + S_CmSquishEye);
	}
	const auto CornersBehind = [&](bool fDrawn) {
		int c = 0;
		for (int i = 0; i < 4; ++i)
		{
			const float x = (i & 1) ? 1.0f : -1.0f, y = (i & 2) ? 1.0f : -1.0f;
			glm::vec3 pos;
			if (fDrawn)
			{
				const glm::vec4 h = pcm->matClipToWorld * glm::vec4(x, y, -1.0f, 1.0f);
				pos = glm::vec3(h) / h.w;
			}
			else
			{
				const glm::vec3 posScreen(x, y, pcm->sNearClip);
				ConvertCmScreenToWorld(pcm, &posScreen, &pos);
			}
			glm::vec3 posFrom = posCenter;
			float uFrom = 0.0f, uTo = 0.0f;
			if (!FFindCmClearInterval(0.0f, int(apso.size()), apso.data(), &posFrom, &pos, &uFrom, &uTo) || uFrom > 0.0f || uTo < 1.0f) ++c;
		}
		return c;
	};
	std::printf("watch cam f=%d t=%.3f pos=%.1f %.1f %.1f fwd=%.3f %.3f %.3f center=%.1f %.1f %.1f sly=%.1f %.1f %.1f r=%.1f wall=%.1f walls=%d "
	            "behind=%d behind43=%d squish=%d near=%.1f cpp=%d ftnd=%d\n", g_cframe, g_clock.t, pcm->pos.x, pcm->pos.y, pcm->pos.z,
	            pcm->mat[0].x, pcm->mat[0].y, pcm->mat[0].z, posCenter.x, posCenter.y, posCenter.z, g_pjt->xf.posWorld.x,
	            g_pjt->xf.posWorld.y, g_pjt->xf.posWorld.z, pcm->sRadiusNearClip, gDistMin, csbiAll, CornersBehind(true),
	            CornersBehind(false), pcm->cptn.ptn == nullptr || !pcm->cptn.ptn->fNoSquish, pcm->sRenderNearClip,
	            pcm->ccpr > 0 ? int(pcm->acpr[0].cpp) : -1, int(pcm->cptn.ftnd));
}

// The effect sounds: what piles up or never ends shows as a growing count of one sound.
static void WatchSounds()
{
	struct LIFE { int sfx; float tStarted, tSeen; };
	static std::map<int, LIFE> s_mpserlife;
	std::map<int, LIFE> mpserlife;
	for (const std::unique_ptr<AMB>& pamb : g_psw->ambOwners)
		if (pamb) mpserlife[pamb->iSerial] = { int(pamb->sfxid), pamb->tStarted, g_clock.t };
	for (const auto& [iserial, life] : s_mpserlife)
		if (!mpserlife.count(iserial)) std::printf("watch sndend f=%d sfx=%d life=%.2f\n", g_cframe, life.sfx, life.tSeen - life.tStarted);
	s_mpserlife = mpserlife;
	static int s_iframe = 0;
	if (++s_iframe % 6 != 0) return;
	static std::set<std::pair<int, int>> s_setReported;
	const auto Report = [](const AMB* pamb, int kind, const char* name, float u)
	{
		if (!s_setReported.emplace(pamb->iSerial, kind).second) return;
		std::printf("watch %s f=%d t=%.2f sfx=%d value=%.2f alo=%d pos=%.0f %.0f %.0f\n", name, g_cframe, g_clock.t,
		            int(pamb->sfxid), u, pamb->palo != nullptr ? int(pamb->palo->oid) : -1, pamb->pos.x, pamb->pos.y, pamb->pos.z);
	};
	if (mpserlife.empty()) s_setReported.clear();
	struct COUNT { int camb = 0, cvoice = 0, cloop = 0; float uVol = 0.0f; };
	std::map<int, COUNT> mpsfxcount;
	COUNT total;
	for (const std::unique_ptr<AMB>& pamb : g_psw->ambOwners)
	{
		if (!pamb) continue;
		COUNT& count = mpsfxcount[int(pamb->sfxid)];
		++count.camb, ++total.camb;
		const float dt = g_clock.t - pamb->tStarted;
		if (pamb->fContinuous && !pamb->fStopped && dt > 1.0f && pamb->parent == nullptr &&
		    (pamb->ppamb == nullptr || *pamb->ppamb != pamb.get()))
			Report(pamb.get(), 1, "sndlost", dt);
		if (!pamb->fContinuous && pamb->lmRepeat.gMin < 0.0f && dt > 5.0f) Report(pamb.get(), 2, "sndlong", dt);
		for (const EFFECTVOICE& voice : pamb->voices)
		{
			if (voice.voice == nullptr) continue;
			const float uVol = voice.soundVolume * voice.toneVolume * pamb->volAttenuated * pamb->autoVolumeScale *
			                   float(voice.envelopeLevel) / 32767.0f;
			const float uGain = EffectVoiceVolume(voice, pamb->volAttenuated * pamb->autoVolumeScale);
			if (!(uGain <= 1.0f)) Report(pamb.get(), 0, "sndhot", uGain);
			++count.cvoice, ++total.cvoice;
			count.cloop += voice.loop, total.cloop += voice.loop;
			count.uVol += uVol, total.uVol += uVol;
		}
	}
	std::printf("watch snd f=%d t=%.2f amb=%d voice=%d loop=%d vol=%.3f", g_cframe, g_clock.t, total.camb, total.cvoice,
	            total.cloop, total.uVol);
	for (const auto& [sfx, count] : mpsfxcount)
		std::printf(" %d:%d/%d/%.3f", sfx, count.camb, count.cvoice, count.uVol);
	std::printf("\n");
}

void ShTestFrame()
{
	if (s_setWatch.empty() || g_psw == nullptr) return;
	struct FLUSH { ~FLUSH() { std::fflush(stdout); } } flush;   // (a smoke run ends with _exit: nothing buffered is lost)
	if (s_setWatch.count("vault"))
		for (LO* plo : AploOfCid(CID_VAULT))
		{
			VAULT* pvault = static_cast<VAULT*>(plo);
			std::printf("watch vault f=%d oid=%d state=%d/%d dials=%d/%d %d/%d %d/%d combo=%d pending=%d\n", g_cframe,
			            int(pvault->oid), int(OidSmaCur(pvault->psmaVault)), int(OidSmaGoal(pvault->psmaVault)),
			            int(OidSmaCur(pvault->atmbl[0].psmaDial)), int(OidSmaGoal(pvault->atmbl[0].psmaDial)),
			            int(OidSmaCur(pvault->atmbl[1].psmaDial)), int(OidSmaGoal(pvault->atmbl[1].psmaDial)),
			            int(OidSmaCur(pvault->atmbl[2].psmaDial)), int(OidSmaGoal(pvault->atmbl[2].psmaDial)),
			            pvault->nCombination, pvault->cpdialogPending);
		}
	if (s_setWatch.count("exit"))
		for (LO* plo : AploOfCid(CID_EXIT))
		{
			const EXIT* pexit = static_cast<const EXIT*>(plo);
			std::printf("watch exit f=%d oid=%d exits=%d t=%.2f\n", g_cframe, int(pexit->oid), int(pexit->exits),
			            g_clock.t - pexit->tExits);
		}
	if (s_setWatch.count("cam")) WatchCamera();
	if (s_setWatch.count("snd")) WatchSounds();
	if (s_setWatch.count("joy") && g_pjt != nullptr)
	{
		static uint32_t s_grf = ~0u;
		static int s_jts = -1;
		uint32_t grf = 0;
		for (int button = 0; button < BTN_MAX; ++button) grf |= uint32_t(g_joy.current[JOY_BUTTON(button)]) << button;
		if (grf != s_grf || int(g_pjt->jts) != s_jts)
			std::printf("watch joy f=%d t=%.2f held=%X state=%d\n", g_cframe, g_clock.t, unsigned(grf), int(g_pjt->jts));
		s_grf = grf, s_jts = int(g_pjt->jts);
	}
	if (s_setWatch.count("charm"))
		for (LO* plo : AploOfCid(CID_CHARM))
			if (static_cast<DPRIZE*>(plo)->dprizes != DPRIZES_Removed)
				std::printf("watch charm f=%d oid=%d state=%d\n", g_cframe, int(plo->oid), int(static_cast<DPRIZE*>(plo)->dprizes));
	if (s_setWatch.count("stick") && PpoCur() != nullptr)
		std::printf("watch stick f=%d x=%.2f y=%.2f push=%.2f pos=%.1f %.1f %.1f\n", g_cframe, g_joy.x, g_joy.y, g_joy.uDeflect,
		            PpoCur()->xf.posWorld.x, PpoCur()->xf.posWorld.y, PpoCur()->xf.posWorld.z);
	if (s_setWatch.count("gl"))
	{
		static int s_cerror = 0, s_cframe = 0;
		for (GLenum error = glGetError(); error != GL_NO_ERROR; error = glGetError())
			std::printf("watch gl f=%d error=0x%X\n", g_cframe, unsigned(error)), ++s_cerror;
		if (++s_cframe % 600 == 0) std::printf("watch gl frames=%d errors=%d\n", s_cframe, s_cerror);
	}
	if (s_setWatch.count("music"))
		std::printf("watch music f=%d paused=%d uis=%d t=%.2f rt=%.2f volume=%.2f duck=%.2f\n", g_cframe, int(FMusicSequencerPaused()),
		            int(g_ui.uis), g_clock.tReal, g_rtClockPowerUp, s_musicVolume, s_dialogMusicDuck);
	if (s_setWatch.count("crfod"))
	{
		// pairs of live roosters (CRFODK): touching (a contact the solver made, what SgsNextCrfodkAI tests) and
		// overlapping (their centres closer than their radii's sum) without touching
		static int s_cframe = 0, s_ctouch = 0, s_coverlap = 0, s_cdie = 0;
		static std::set<LO*> s_setAlive;
		std::vector<CRFODK*> apcrfodk;
		for (CRFOD* pcrfod = static_cast<CRFOD*>(g_psw->dlCrfod.psoFirst); pcrfod != nullptr;
		     pcrfod = static_cast<CRFOD*>(pcrfod->dleCrfod.psoNext))
			if (FIsBasicDerivedFrom(pcrfod, CID_CRFODK) && pcrfod->sgs != SGS_Dying && FIsLoInWorld(pcrfod))
				apcrfodk.push_back(static_cast<CRFODK*>(pcrfod));
		static std::set<LO*> s_setPlaced;
		static int s_cframePlaced = 0;
		PO* ppo = PpoCur();
		if (s_dCrfodPair >= 0.0f && ppo != nullptr && apcrfodk.size() == 2 && !s_setPlaced.count(apcrfodk[0]) &&
		    !s_setPlaced.count(apcrfodk[1]))
		{
			s_setPlaced = { apcrfodk[0], apcrfodk[1] };
			s_cframePlaced = g_cframe;
			for (int i = 0; i < 2; ++i)
			{
				glm::vec3 pos = ppo->xf.posWorld + glm::vec3(600.0f, i == 0 ? -s_dCrfodPair * 0.5f : s_dCrfodPair * 0.5f, 0.0f);
				TranslateSoToPosSafe(apcrfodk[i], &pos, &g_normalZ);
			}
			std::printf("watch crfod f=%d pair placed %.0f apart\n", g_cframe, s_dCrfodPair);
		}
		std::set<LO*> setAlive(apcrfodk.begin(), apcrfodk.end());
		for (LO* plo : s_setAlive)
			if (!setAlive.count(plo) && s_setPlaced.erase(plo) != 0)
				std::printf("watch crfod f=%d placed rooster gone after %d frames, %.0f from the player\n", g_cframe,
				            g_cframe - s_cframePlaced,
				            ppo != nullptr ? glm::distance(static_cast<ALO*>(plo)->xf.posWorld, ppo->xf.posWorld) : -1.0f);
		for (LO* plo : s_setAlive)
			if (!setAlive.count(plo)) ++s_cdie;
		s_setAlive = setAlive;
		for (size_t i = 0; i < apcrfodk.size(); ++i)
			for (size_t j = i + 1; j < apcrfodk.size(); ++j)
			{
				const float dist = glm::distance(apcrfodk[i]->xf.posWorld, apcrfodk[j]->xf.posWorld);
				const float sSelf = apcrfodk[i]->sRadiusSelf + apcrfodk[j]->sRadiusSelf;
				if (s_setWatch.count("crfodnear") && dist <= 1.5f * sSelf)
					std::printf("watch crfodnear f=%d dist=%.1f self=%.1f all=%.1f touching=%d sphere=%d%d\n", g_cframe, dist, sSelf,
					            apcrfodk[i]->sRadiusAll + apcrfodk[j]->sRadiusAll, int(FTouching(apcrfodk[i], apcrfodk[j])),
					            int(apcrfodk[i]->fSphere), int(apcrfodk[j]->fSphere));
				if (FTouching(apcrfodk[i], apcrfodk[j])) ++s_ctouch;
				else if (glm::distance(apcrfodk[i]->xf.posWorld, apcrfodk[j]->xf.posWorld) <
				         0.8f * (apcrfodk[i]->sRadiusAll + apcrfodk[j]->sRadiusAll))
					++s_coverlap;
			}
		if (++s_cframe % 60 == 0)
			std::printf("watch crfod f=%d t=%.1f alive=%d touching=%d overlapping=%d gone=%d\n", g_cframe, g_clock.t,
			            int(apcrfodk.size()), s_ctouch, s_coverlap, s_cdie);
	}
	if (s_setWatch.count("mts"))
		std::printf("watch mts f=%d state=%d timer=%.2f\n", g_cframe, int(g_note.mtsState), g_timer.dt);
}
