// ShadowNet in Sly 1 (shadownet.h).
#include "shadownet.h"

#include "mods.h"
#include "../content.h"
#include "../font.h"
#include "../game.h"
#include "../gl.h"
#include "../glshaders.h"
#include "../prompt.h"
#include "../save.h"
#include "../screen.h"
#include "../sound.h"
#include "../../platform/platform.h"

#include <safehouse/shadownet/crosssave.h>
#include <safehouse/shadownet/mods.h>
#include <safehouse/shadownet/speedrun.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>

namespace
{
#include "shadownet_text.inc"

const char* ShText(SHTX tx)
{
	const char* const* a = s_aachzShText[tx];
	if (FJapaneseContent())
		return a[5];
	if (FKoreanContent())
		return a[6];
	return ContentUiText(a[0], a[1], a[2], a[3], a[4]);
}
std::string StrFill(SHTX tx, int a, int b)
{
	char ach[512];
	std::snprintf(ach, sizeof(ach), ShText(tx), a, b);
	return ach;
}

// ------------------------------------------------------------------------------------------------ Cross-Saves
using namespace shadownet::crosssave;

enum class CLOUDSTEP { None, Wait, Menu, AskUpload, Message };
CLOUDSTEP s_step = CLOUDSTEP::None;
bool s_fUploadPick = false;
int s_slotUpload = -1;
int s_slotTarget = -1;
int s_revision = 0;
Meta s_meta;
std::string s_title;
RESPK s_arespk[4]{};
int s_crespk = 0;

Session& session()
{
	static Session s("sly1", cane::UserDirectory());
	return s;
}

// a save's line as the slot menus show it (prompt.cpp BuildSaveSlotText): percent, level, play time
std::string StrMeta(const Meta& m)
{
	std::string line;
	const auto& p = m.progress;
	if (p.contains("percent") && p["percent"].is_number_integer() && p.contains("level") && p["level"].is_number_integer() &&
		p.contains("dt") && p["dt"].is_number())
	{
		char ach[64];
		BuildSaveSlotTextParts(p["percent"].get<int>(), p["level"].get<int>(), p["dt"].get<float>(), ach);
		line = ach;
	}
	else
		line = m.summary;
	std::string detail = shadownet::formatTime(m.uploadedAt);
	if (!m.platform.empty())
		detail += "   " + m.platform;
	if (!m.version.empty())
		detail += " " + m.version;
	return line + "\n" + detail;
}

const char* PchzOutcome(Outcome o)
{
	switch (o)
	{
	case Outcome::NoSave: return ShText(SHTX_CloudNoSave);
	case Outcome::Network: return ShText(SHTX_CloudNetwork);
	case Outcome::SignedOut: return ShText(SHTX_CloudSignIn);
	case Outcome::Unverified: return ShText(SHTX_CloudVerify);
	case Outcome::Unavailable: return ShText(SHTX_CloudOfficial);
	case Outcome::Unreadable: return ShText(SHTX_CloudUnreadable);
	case Outcome::WriteFailed: return ShText(SHTX_CloudWriteFailed);
	default: return ShText(SHTX_CloudFailed);
	}
}

void SetStep(PROMPT* pprompt, CLOUDSTEP step, const std::string& title)
{
	s_step = step;
	s_title = title;
	s_crespk = 0;
	switch (step)
	{
	case CLOUDSTEP::Menu:
		if (s_meta.exists)
			s_arespk[s_crespk++] = RESPK_ShDownload;
		s_arespk[s_crespk++] = RESPK_ShUpload;
		s_arespk[s_crespk++] = RESPK_Back;
		break;
	case CLOUDSTEP::AskUpload:
		s_arespk[s_crespk++] = RESPK_Yes;
		s_arespk[s_crespk++] = RESPK_No;
		break;
	case CLOUDSTEP::Message:
		s_arespk[s_crespk++] = RESPK_Continue;
		break;
	default: break;
	}
	if (pprompt == nullptr)
		return;
	if (pprompt->prk == PRK_ShCloud)
		SetPromptPrk(pprompt);   // (the new text and responses, the box sized for them)
	else
		SetPrompt(pprompt, PRP_Memcard, PRK_ShCloud);
}

void Close(PROMPT* pprompt)
{
	session().cancel();
	s_step = CLOUDSTEP::None;
	if (pprompt != nullptr)
		SetPrompt(pprompt, PRP_Memcard, PRK_Nil);
}

void AskUpload(PROMPT* pprompt)
{
	std::string title = ShText(SHTX_CloudUploadAsk);
	if (s_meta.exists)
		title = std::string(ShText(SHTX_CloudReplace)) + "\n" + StrMeta(s_meta) + "\n\n" + title;
	SetStep(pprompt, CLOUDSTEP::AskUpload, title);
}

int SlotFree()
{
	for (int slot = 0; slot < SAVE_SLOT_COUNT; ++slot)
		if (g_saveData.saveData[slot].dt == 0.0f)
			return slot;
	return -1;
}

void Describe(int slot, std::string& summary, shadownet::json& progress, int64_t& savedAt)
{
	const GS& gs = g_saveData.saveData[slot];
	const int percent = CalculatePercentCompletion(&gs);
	const int levelId = (gs.gameWorldCur << 8) | gs.worldLevelCur;
	const char* level = PchzFriendlyFromLevelId(levelId);
	const int minutes = std::max(static_cast<int>(gs.dt / 60.0f), 1);
	char ach[160];
	std::snprintf(ach, sizeof(ach), "%d%% - %s - %d:%02d", percent, level ? level : "?", minutes / 60, minutes % 60);
	summary = ach;
	int keys = 0;
	for (int world = 0; world < 6; ++world)
		keys += gs.aws[world].ckey;
	progress = { {"percent", percent}, {"level", levelId}, {"dt", gs.dt}, {"keys", keys} };
	std::error_code ec;
	const auto t = std::filesystem::last_write_time(shadownet::saves::slotFile("sly1", cane::UserDirectory(), slot), ec);
	savedAt = ec ? static_cast<int64_t>(std::time(nullptr)) : shadownet::saves::unixTime(t);
}
}

int g_iShSlotPage = 0;

int IrespkShCloudDefault() { return s_step == CLOUDSTEP::AskUpload ? 1 : 0; }   // (No first, as the game's overwrite question)

const char* PchzShSlotPage()
{
	static char s_ach[64];
	std::snprintf(s_ach, sizeof(s_ach), ShText(SHTX_SlotPage), g_iShSlotPage + 1, SAVE_SLOT_PAGES);
	return s_ach;
}

void ShCloudOpen(PROMPT* pprompt)
{
	s_fUploadPick = false;
	s_slotUpload = -1;
	s_revision = 0;
	s_meta = Meta{};
	if (const Outcome o = session().readiness(); o != Outcome::Ok)
	{
		std::printf("shadownet: cross-saves not available (%d)\n", static_cast<int>(o));
		SetStep(pprompt, CLOUDSTEP::Message, PchzOutcome(o));
		return;
	}
	SetStep(pprompt, CLOUDSTEP::Wait, ShText(SHTX_CloudWait));
	session().fetchMeta();
}

bool FShCloudUploadPick() { return s_fUploadPick; }

void ShCloudUploadPicked(PROMPT* pprompt, int slot)
{
	s_fUploadPick = false;
	if (slot < 0)
		return;
	s_slotUpload = slot;
	s_revision = s_meta.exists ? s_meta.revision : 0;
	AskUpload(pprompt);
}

const char* PchzShCloudTitle() { return s_title.c_str(); }

RESPK* ArespkShCloud(int* pcrespk)
{
	if (pcrespk != nullptr)
		*pcrespk = s_crespk;
	return s_arespk;
}

const char* PchzShUploadPickTitle() { return ShText(SHTX_UploadPick); }

const char* PchzShRespk(RESPK respk)
{
	switch (respk)
	{
	case RESPK_ShCrossSaves: return ShText(SHTX_CrossSavesMenu);
	case RESPK_ShUpload: return ShText(SHTX_UploadMenu);
	case RESPK_ShDownload: return ShText(SHTX_Download);
	default: return nullptr;
	}
}

void ExecuteShCloud(PROMPT* pprompt, RESPK respk)
{
	switch (s_step)
	{
	case CLOUDSTEP::Menu:
		if (respk == RESPK_ShDownload && s_meta.exists)
		{
			SetStep(pprompt, CLOUDSTEP::Wait, ShText(SHTX_CloudWait));
			session().download(s_slotTarget, s_meta);
			return;
		}
		if (respk == RESPK_ShUpload)
		{
			// (back to the slots: the save to upload is picked there)
			s_fUploadPick = true;
			s_step = CLOUDSTEP::None;
			SetPrompt(pprompt, PRP_Memcard, PRK_Nil);
			if (pprompt->prk != PRK_Nil)
				SetPromptPrk(pprompt);
			return;
		}
		Close(pprompt);
		return;
	case CLOUDSTEP::AskUpload:
		if (respk == RESPK_Yes && s_slotUpload >= 0)
		{
			std::string summary;
			shadownet::json progress;
			int64_t savedAt = 0;
			Describe(s_slotUpload, summary, progress, savedAt);
			SetStep(pprompt, CLOUDSTEP::Wait, ShText(SHTX_CloudWait));
			session().upload(s_slotUpload, summary, progress, savedAt, s_revision);
			return;
		}
		Close(pprompt);
		return;
	case CLOUDSTEP::Wait:
		return;   // (no responses while waiting; Back drops the request: CancelShCloud)
	default:
		Close(pprompt);
		return;
	}
}

void CancelShCloud(PROMPT* pprompt) { Close(pprompt); }

void UpdateShCloud(PROMPT* pprompt)
{
	if (s_step != CLOUDSTEP::Wait)
		return;
	Result r;
	if (!session().poll(r))
		return;
	if (!r.message.empty())
		std::printf("shadownet: %s\n", r.message.c_str());
	switch (r.op)
	{
	case Op::Meta:
		if (!r.ok())
		{
			SetStep(pprompt, CLOUDSTEP::Message, PchzOutcome(r.outcome));
			return;
		}
		s_meta = r.meta;
		if (!s_meta.exists)
		{
			SetStep(pprompt, CLOUDSTEP::Menu, ShText(SHTX_CloudNoSave));
			return;
		}
		s_slotTarget = SlotFree();
		{
			const std::string ask = s_slotTarget >= 0 ? StrFill(SHTX_CloudDownloadAsk, s_slotTarget + 1, s_slotTarget / SAVE_SLOT_ROWS + 1)
			                                          : std::string(ShText(SHTX_CloudSlotsFull));
			if (s_slotTarget < 0)
				s_slotTarget = 0;   // (all 30 in use: over Save 1, as the warning says; a backup is kept)
			SetStep(pprompt, CLOUDSTEP::Menu, std::string(ShText(SHTX_CloudSave)) + "\n" + StrMeta(s_meta) + "\n\n" + ask);
		}
		return;
	case Op::Upload:
		if (r.outcome == Outcome::Conflict)
		{
			// (the cloud save changed since the player saw it: shown again)
			s_meta = r.meta;
			s_revision = s_meta.revision;
			AskUpload(pprompt);
			return;
		}
		if (r.ok())
			std::printf("shadownet: save %d uploaded (revision %d)\n", s_slotUpload + 1, r.meta.revision);
		SetStep(pprompt, CLOUDSTEP::Message, r.ok() ? ShText(SHTX_CloudUploaded) : PchzOutcome(r.outcome));
		return;
	case Op::Download:
		if (r.ok())
		{
			ShReloadSaveSlot(&g_saveData, r.slot);
			std::printf("shadownet: the cloud save downloaded into slot %d\n", r.slot + 1);
			SetStep(pprompt, CLOUDSTEP::Message, StrFill(SHTX_CloudDownloaded, r.slot + 1, r.slot / SAVE_SLOT_ROWS + 1));
		}
		else
			SetStep(pprompt, CLOUDSTEP::Message, PchzOutcome(r.outcome));
		return;
	default:
		SetStep(pprompt, CLOUDSTEP::Message, ShText(SHTX_CloudFailed));
		return;
	}
}

// ------------------------------------------------------------------------------------------------ speedrunner mode
namespace
{
using shadownet::speedrun::Run;
std::unique_ptr<Run> s_prun;
double s_tCheck = 0.0;

bool FAllKeys(const GS* pgs)
{
	for (const LEVELINFO& levelInfo : g_levelTable)
	{
		if ((static_cast<uint32_t>(levelInfo.task) & FLS_KeyCollected) == 0)
			continue;
		const int world = levelInfo.levelID >> 8, level = levelInfo.levelID & 0xFF;
		if (world < 0 || world >= 6 || level < 0 || level >= 9)
			continue;
		if ((static_cast<uint32_t>(pgs->aws[world].als[level].grfls) & FLS_KeyCollected) == 0)
			return false;
	}
	return true;
}

void Finish(const char* why)
{
	if (!s_prun || !s_prun->running())
		return;
	// (shadownet/mods.h: the Mods folder's files outside its Textures / Languages folders count; Sly 1 has no packages)
	const auto mods = shadownet::mods::active(ModsDirectory(), {}, true);
	s_prun->finish(g_fDeveloperDebugMode, mods, { {"end", why} });
	std::printf("speedrun: %s finished (%s) in %s\n", shadownet::speedrun::board().c_str(), why,
		shadownet::formatTimeMs(s_prun->ms()).c_str());
}

std::string StrStatus()
{
	if (!s_prun)
		return {};
	using S = Run::State;
	using B = shadownet::speedrun::Block;
	switch (s_prun->state())
	{
	case S::Sending: return ShText(SHTX_SpeedrunSending);
	case S::Sent: return ShText(s_prun->personalBest() ? SHTX_SpeedrunBest : SHTX_SpeedrunSent);
	case S::Failed: return ShText(s_prun->errorCode() == "network" ? SHTX_CloudNetwork : SHTX_SpeedrunNotSent);
	case S::Blocked:
		switch (s_prun->block())
		{
		case B::DebugMode: return ShText(SHTX_SpeedrunDebug);
		case B::Mods: return ShText(SHTX_SpeedrunMods);
		case B::Unverified: return ShText(SHTX_CloudVerify);
		case B::Unavailable: return ShText(SHTX_CloudOfficial);
		default: return ShText(SHTX_CloudSignIn);
		}
	default: return {};
	}
}
}

void ShSpeedrunInit()
{
	shadownet::speedrun::init(cane::UserDirectory());
	if (!shadownet::speedrun::active())
		return;
	s_prun = std::make_unique<Run>("sly1");
	std::printf("speedrun: %s (a fresh save folder; the timer starts with the new game)\n", shadownet::speedrun::board().c_str());
}

void ShSpeedrunNewGame()
{
	if (!s_prun || s_prun->state() != Run::State::Idle)
		return;
	s_prun->start();
	std::printf("speedrun: the timer starts\n");
}

void ShSpeedrunEnding(int completionFlag)
{
	if (!s_prun || !s_prun->running() || completionFlag != 2)
		return;
	const std::string cat = shadownet::speedrun::category();
	if (cat == "any")
		Finish("Clockwerk");
	else if (cat == "all-keys" && g_pgsCur != nullptr && FAllKeys(g_pgsCur))
		Finish("Clockwerk, every key");
}

void ShSpeedrunFrame()
{
	if (!s_prun)
		return;
	s_prun->poll();
	if (!s_prun->running())
		return;
	// (test: SLY2N_SPEEDRUNEND=S ends the run once the timer passes S seconds: the submission and its refusals)
	if (static const char* const s_psz = std::getenv("SLY2N_SPEEDRUNEND");
		s_psz && s_prun->ms() >= static_cast<int64_t>(std::atof(s_psz) * 1000.0))
	{
		Finish("test");
		return;
	}
	const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	if (t - s_tCheck < 0.25)
		return;
	s_tCheck = t;
	if (shadownet::speedrun::category() == "100" && g_pgsCur != nullptr && CalculatePercentCompletion(g_pgsCur) >= 100)
		Finish("100%");
}

void ShDrawSpeedrun()
{
	if (!s_prun || g_pfont == nullptr)
		return;
	const std::string cat = shadownet::speedrun::category();
	const std::string title = cat == "100" ? "100%" : cat == "all-keys" ? "All Keys" : "Any%";
	const std::string time = shadownet::formatTimeMs(s_prun->ms());
	const std::string status = StrStatus();
	const bool fDone = !s_prun->running() && s_prun->state() != Run::State::Idle;

	CFontBrx* pfont = g_pfont;
	const float scale = g_gl.uiScale * 0.45f;
	const float xRight = g_gl.width - 20.0f * g_gl.uiScale;
	float y = 18.0f * g_gl.uiScale;
	struct LINE { std::string s; float k; glm::vec4 c; };
	const LINE aline[] = {
		{ title, 0.75f, glm::vec4(0.75f, 0.75f, 0.75f, 1.0f) },
		{ time, 1.6f, fDone ? glm::vec4(1.0f, 0.82f, 0.25f, 1.0f) : glm::vec4(1.0f) },
		{ status, 0.7f, glm::vec4(0.8f, 0.8f, 0.8f, 1.0f) },
	};
	// the plate under the lines
	float dxMax = 0.0f, dyAll = 0.0f;
	for (const LINE& l : aline)
	{
		if (l.s.empty())
			continue;
		pfont->PushScaling(scale * l.k, scale * l.k);
		CRichText text(const_cast<char*>(l.s.c_str()), pfont);
		dxMax = std::max(dxMax, text.Dx());
		dyAll += static_cast<float>(pfont->m_dyUnscaled) * pfont->m_ryScale;
		pfont->PopScaling();
	}
	glBlotShader.Use();
	pfont->SetupDraw();
	BindBlotTexture(whiteTex);
	RenderGlyphQuad(xRight - dxMax - 12.0f * scale, y - 6.0f * scale, dxMax + 24.0f * scale, dyAll + 12.0f * scale, 0.0f, 0.0f, 1.0f, 1.0f,
		glm::vec4(0.0f, 0.0f, 0.0f, 0.55f));
	for (const LINE& l : aline)
	{
		if (l.s.empty())
			continue;
		pfont->PushScaling(scale * l.k, scale * l.k);
		const float dy = static_cast<float>(pfont->m_dyUnscaled) * pfont->m_ryScale;
		CRichText text(const_cast<char*>(l.s.c_str()), pfont);
		const float dx = text.Dx();
		CTextBox box;
		box.SetPos(xRight - dx, y);
		box.SetSize(dx + 4.0f, dy);
		glm::vec4 color = l.c;
		box.SetTextColor(&color);
		box.SetHorizontalJust(JH_Left);
		box.SetVerticalJust(JV_Top);
		text.Draw(&box, nullptr);
		pfont->PopScaling();
		y += dy;
	}
}
