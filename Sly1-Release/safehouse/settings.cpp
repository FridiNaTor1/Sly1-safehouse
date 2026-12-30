// See settings.h.
#include "settings.h"
#include "pcinput.h"
#include "frame.h"
#include "../save.h"
#include "../Input.h"
#include "../gl.h"
#include "../../platform/platform.h"
#include <safehouse/monitor_select.h>
#if defined(__SWITCH__)
#include <safehouse/switch/io_worker.h>
#endif
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
namespace st = cane::settings;

st::Sly1Settings s_model = st::sly1Defaults();
// The values last given to the game or taken from it (after its own validation); a save writes the fields that differ.
VIDEOSAVESETTINGS s_given{};
bool s_fGiven = false;
// The first save after a load: the game's validation of the given values (not the player's choice) becomes the baseline.
bool s_fBaselinePending = false;
bool s_fUnreadable = false;

std::vector<cane::monitor::Info> Monitors(std::vector<GLFWmonitor*>* handles = nullptr)
{
	std::vector<cane::monitor::Info> list;
	int count = 0;
	GLFWmonitor** monitors = glfwGetMonitors(&count);
	GLFWmonitor* primary = glfwGetPrimaryMonitor();
	for (int i = 0; monitors != nullptr && i < count; ++i)
	{
		cane::monitor::Info m;
		if (const char* name = glfwGetMonitorName(monitors[i])) m.name = cane::monitor::trim(name);
		glfwGetMonitorPos(monitors[i], &m.x, &m.y);
		m.primary = monitors[i] == primary;
		list.push_back(m);
		if (handles) handles->push_back(monitors[i]);
	}
	return list;
}

// The bindings: SafeHouse writes mouse buttons as 2000 + button (system_settings.h), ProjectCane as -1000 - button.
int KeyToGame(int key)
{
	if (key >= st::kMouseBindingBase && key < st::kMouseBindingBase + st::kMouseButtonCount)
		return MouseBindingFromButton(key - st::kMouseBindingBase);
	if (st::mouseBinding(key)) return FMouseBinding(key) ? key : GLFW_KEY_UNKNOWN;   // (the wheel: Input.h's codes are SafeHouse's)
	return key;
}
int KeyFromGame(int key)
{
	if (FMouseBinding(key)) return st::kMouseBindingBase + MouseButtonFromBinding(key);
	return key;
}

VIDEOSAVESETTINGS ToGame(const st::Sly1Settings& s)
{
	const st::SystemSettings& y = s.system;
	VIDEOSAVESETTINGS v{};
	v.fogType = y.fogType;
	v.msaaEnabled = y.msaaEnabled;
	v.msaaSamples = y.msaaSamples;
	v.frameRate = y.frameRate;
	v.internalResolutionHeight = y.internalResolutionHeight;
	v.drawDistance = y.drawDistance;
	v.windowMode = y.windowMode;
	v.vsyncEnabled = y.vsyncEnabled;
	v.aspectMode = y.aspectMode;
	v.guiScale = y.guiScale;
	v.guiStyle = y.guiStyle;
	for (int i = 0; i < BTN_MAX && i < st::kBindingCount; ++i)
	{
		v.keyboardBindings[i] = KeyToGame(y.keyboardBindings[i]);
		v.gamepadBindings[i] = y.gamepadBindings[i];
	}
	v.disableControllerInputWhenUnfocused = y.disableControllerInputWhenUnfocused;
	v.lastSaveSlot = y.lastSaveSlot;
	v.stereoEnabled = y.stereoEnabled;
	v.musicVolume = y.musicVolume;
	v.soundEffectsVolume = y.soundEffectsVolume;
	v.dialogueVolume = y.dialogueVolume;
	v.mouseCameraEnabled = y.mouseCamera;
	// (upstream's Dialogue Skip Controls, L1 / R1 through binocucom lines, are off: every conversation takes the
	// cutscenes' hold-to-skip, skipcut.h; the old Settings.ini key became Instant Skip Cutscenes, sly1_settings.h)
	v.cutsceneSkipControlsEnabled = 0;
	v.mouseCameraSensitivity = static_cast<float>(y.mouseSensitivity) / 100.0f;
	v.autoIconify = s.sly1.autoIconify;
	v.anisotropicFiltering = y.anisotropy;
	v.outputGamma = s.sly1.gamma;
	v.textureFiltering = s.sly1.textureFiltering;
	// (the monitor by index: SafeHouse's identifier tells apart two monitors of the same name)
	const std::vector<cane::monitor::Info> monitors = Monitors();
	v.monitorIndex = (std::max)(0, cane::monitor::resolve(monitors, cane::monitor::load(y.monitor)));
	v.resolutionScalePercent = s.sly1.resolutionScale;
	v.controllerDeadzone = s.sly1.deadZone;
	// (the output device by name, Sly 2's [Audio] Output Device; an older file's Windows endpoint id until the game has
	// turned it into a name: sound.cpp SetAudioOutputDeviceId)
	std::snprintf(v.audioOutputDeviceId, sizeof(v.audioOutputDeviceId), "%s",
		(s.game.outputDevice.empty() ? s.sly1.audioDeviceId : s.game.outputDevice).c_str());
	v.monitorName[0] = '\0';
	return v;
}

// The fields of v that differ from was, into s.
void FromGame(st::Sly1Settings& s, const VIDEOSAVESETTINGS& v, const VIDEOSAVESETTINGS* was)
{
	st::SystemSettings& y = s.system;
#define SH_CHANGED(field) (was == nullptr || std::memcmp(&v.field, &was->field, sizeof(v.field)) != 0)
	if (SH_CHANGED(fogType)) y.fogType = v.fogType;
	if (SH_CHANGED(msaaEnabled) || SH_CHANGED(msaaSamples)) y.msaaEnabled = v.msaaEnabled, y.msaaSamples = v.msaaSamples;
	if (SH_CHANGED(frameRate)) y.frameRate = v.frameRate;
	if (SH_CHANGED(internalResolutionHeight)) y.internalResolutionHeight = v.internalResolutionHeight;
	if (SH_CHANGED(drawDistance)) y.drawDistance = v.drawDistance;
	if (SH_CHANGED(windowMode)) y.windowMode = v.windowMode;
	if (SH_CHANGED(vsyncEnabled)) y.vsyncEnabled = v.vsyncEnabled;
	if (SH_CHANGED(aspectMode)) y.aspectMode = v.aspectMode;
	if (SH_CHANGED(guiScale)) y.guiScale = v.guiScale;
	if (SH_CHANGED(guiStyle)) y.guiStyle = v.guiStyle;
	for (int i = 0; i < BTN_MAX && i < st::kBindingCount; ++i)
	{
		if (was == nullptr || v.keyboardBindings[i] != was->keyboardBindings[i]) y.keyboardBindings[i] = KeyFromGame(v.keyboardBindings[i]);
		if (was == nullptr || v.gamepadBindings[i] != was->gamepadBindings[i]) y.gamepadBindings[i] = v.gamepadBindings[i];
	}
	if (SH_CHANGED(disableControllerInputWhenUnfocused)) y.disableControllerInputWhenUnfocused = v.disableControllerInputWhenUnfocused;
	if (SH_CHANGED(lastSaveSlot)) y.lastSaveSlot = v.lastSaveSlot;
	if (SH_CHANGED(stereoEnabled)) y.stereoEnabled = v.stereoEnabled;
	if (SH_CHANGED(musicVolume)) y.musicVolume = v.musicVolume;
	if (SH_CHANGED(soundEffectsVolume)) y.soundEffectsVolume = v.soundEffectsVolume;
	if (SH_CHANGED(dialogueVolume)) y.dialogueVolume = v.dialogueVolume;
	if (SH_CHANGED(mouseCameraEnabled)) y.mouseCamera = v.mouseCameraEnabled;
	if (SH_CHANGED(mouseCameraSensitivity))
		y.mouseSensitivity = std::clamp(static_cast<int>(std::lround(v.mouseCameraSensitivity * 100.0f)), 10, 500);
	if (SH_CHANGED(autoIconify)) s.sly1.autoIconify = v.autoIconify;
	if (SH_CHANGED(anisotropicFiltering)) y.anisotropy = v.anisotropicFiltering;
	if (SH_CHANGED(outputGamma)) s.sly1.gamma = v.outputGamma;
	if (SH_CHANGED(textureFiltering)) s.sly1.textureFiltering = v.textureFiltering;
	if (SH_CHANGED(monitorIndex))
	{
		const std::vector<cane::monitor::Info> monitors = Monitors();
		const int index = v.monitorIndex;
		const bool primary = index >= 0 && index < static_cast<int>(monitors.size()) && monitors[static_cast<size_t>(index)].primary;
		cane::monitor::store(y.monitor, primary ? std::string() : cane::monitor::idOf(monitors, index));
	}
	if (SH_CHANGED(resolutionScalePercent)) s.sly1.resolutionScale = v.resolutionScalePercent;
	if (SH_CHANGED(controllerDeadzone)) s.sly1.deadZone = v.controllerDeadzone;
	if (SH_CHANGED(audioOutputDeviceId))
	{
		s.game.outputDevice = cane::audio::cleanName(v.audioOutputDeviceId);
		// (the old Output Device ID, kept among the unknown keys until now: sly1_settings.h sly1Upgrade)
		s.sly1.audioDeviceId.clear();
		if (cane::ini::Section* audio = s.unknown.section("Audio"))
			audio->entries.erase(std::remove_if(audio->entries.begin(), audio->entries.end(), [](const cane::ini::Entry& e)
				{ return cane::ini::keyForm(e.key) == cane::ini::keyForm("Output Device ID"); }), audio->entries.end());
	}
#undef SH_CHANGED
}
}

int ShKeyToGame(int key) { return KeyToGame(key); }
int ShKeyFromGame(int key) { return KeyFromGame(key); }

// The input options beside VIDEOSAVESETTINGS (pcinput.h), the rhythm minigame's keys and the skip's bindings among them.
static void InputFromModel()
{
	for (int i = 0; i < st::kSly1RhythmKeyCount; ++i)
		g_rhythmKeyBindings[size_t(i)] = s_model.sly1.rhythmKeys[size_t(i)];
	g_skipKeyBinding = KeyToGame(s_model.sly1.skipKey);
	g_skipPadBinding = s_model.sly1.skipPad;
	PcInputFromSettings(s_model.system);   // (last: the test switches, SLY1_PCOPT, over the file's values)
}

bool ShLoadSystemSettings(VIDEOSAVESETTINGS* settings)
{
	const auto userDir = cane::userDirectory();
#if defined(__SWITCH__)
	CaneIo::Drain();   // (a queued settings write lands first)
#endif
	const st::Sly2Load result = st::loadSly1(userDir, s_model);
	s_fUnreadable = result == st::Sly2Load::Unreadable;
	std::printf("settings: %s (%s)\n", cane::utf8(st::sly1SettingsPath(userDir)).c_str(),
		result == st::Sly2Load::Ok ? "read" : result == st::Sly2Load::Migrated ? "made from Saves/system_settings.dat" :
		result == st::Sly2Load::Missing ? "new" : "unreadable: not written this run");
#if defined(__ANDROID__) || defined(CANE_IOS) || defined(__SWITCH__)
	// (the phones and the Quest: a new profile starts from SafeHouse's defaults, as its launcher writes them, e.g. the 3D
	// scene at 720 lines instead of a phone panel's full resolution; the Switch: its Modern interface; elsewhere the
	// game's own defaults)
	if (result == st::Sly2Load::Missing)
		s_model = st::sly1Defaults();
	InputFromModel();
#else
	InputFromModel();
	if (result == st::Sly2Load::Missing)
		return false;
#endif
	*settings = ToGame(s_model);
	settings->frameRate = ShSupportedFrameRate(settings->frameRate);   // (a PC's 144 on the Switch: frame.h)
	s_given = *settings;
	s_fGiven = true;
	s_fBaselinePending = true;
	return true;
}

bool ShSaveSystemSettings(const VIDEOSAVESETTINGS& settings)
{
	if (s_fUnreadable)
		return false;
	if (s_fBaselinePending)
	{
		// (the game's validation of the file's values: the file keeps them as they are)
		s_fBaselinePending = false;
		s_given = settings;
	}
	FromGame(s_model, settings, s_fGiven ? &s_given : nullptr);
	s_given = settings;
	s_fGiven = true;
	// (the file read again: keys this build does not know, written by hand or by a newer launcher, are kept)
	const auto userDir = cane::userDirectory();
#if defined(__SWITCH__)
	// (on the settings thread, so the SD card never stalls a menu)
	return CaneIo::QueueSettings([userDir, model = s_model]() mutable
	{
		st::Sly1Settings onDisk;
		if (st::loadSly1(userDir, onDisk) == st::Sly2Load::Ok)
			model.unknown = onDisk.unknown;
		return st::saveSly1(userDir, model);
	});
#else
	st::Sly1Settings onDisk;
	if (st::loadSly1(userDir, onDisk) == st::Sly2Load::Ok)
		s_model.unknown = onDisk.unknown;
	return st::saveSly1(userDir, s_model);
#endif
}

const cane::settings::Sly1Settings& ShSettings() { return s_model; }
cane::settings::Sly1Settings& ShSettingsMutable() { return s_model; }

int ShRendererSetting()
{
	st::Sly1Settings s = st::sly1Defaults();
	if (st::loadSly1(cane::userDirectory(), s) == st::Sly2Load::Missing)
		return 0;
	return (std::clamp)(s.system.renderer, 0, 2);
}
