#include "main.h"
#include "hide.h"
#include "update.h"
#include "jump.h"
#include "pipe.h"
#include "target.h"
#include "sensor.h"
#include "save.h"
#include "fmv.h"
#include "sound.h"
#include "tv.h"
#include "resource1.h"
#include "runtime_error.h"
#include "emitter.h"
#include "blip.h"
#include "content.h"
#include "safehouse/mods.h"
#include "safehouse/texmod.h"
#include "safehouse/musmod.h"
#if defined(CANE_SAFEHOUSE)
#include "safehouse/prompt_glyphs.h"
#endif
#include "../platform/platform.h"
#ifdef CANE_MULTIPLAYER
#include "network/players.h"
#include "network/upscale.h"
#include "network/engine.h"
#include "network/command_line.h"
#endif
#if defined(CANE_SAFEHOUSE)
#include "safehouse/frame.h"
#include "safehouse/skipcut.h"
#include "safehouse/launcher.h"
#include "safehouse/debugmenu.h"
#include "safehouse/shadownet.h"
#include "safehouse/coop.h"
#endif
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <iostream>
#include <thread>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

bool g_fDeveloperDebugMode = false;

namespace
{
void LoadDebugModeSetting()
{
	g_fDeveloperDebugMode = cane::DebugMode();
}

class FramePacer
{
public:
    using Clock = std::chrono::steady_clock;

    FramePacer()
        : m_deadline(Clock::now())
    {
#ifdef _WIN32
        // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION is 0x2. Use the value directly
        // so this still builds with Windows SDKs that predate the named flag.
        m_timer = CreateWaitableTimerExW(
            nullptr, nullptr, 0x2, TIMER_MODIFY_STATE | SYNCHRONIZE);

        if (m_timer == nullptr)
            m_timer = CreateWaitableTimerExW(
                nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
#endif
    }

    ~FramePacer()
    {
#ifdef _WIN32
        if (m_timer != nullptr)
            CloseHandle(m_timer);
#endif
    }

    void Wait()
    {
        constexpr auto kSpinMargin = std::chrono::microseconds(500);
        if (m_frameRate != g_targetFrameRate)
        {
            m_frameRate = g_targetFrameRate;
            m_deadline = Clock::now();
        }

        const auto frameDuration = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / static_cast<double>(m_frameRate)));

        m_deadline += frameDuration;
        auto now = Clock::now();

        if (now >= m_deadline)
        {
            // Drop missed presentation deadlines. The next call schedules one
            // complete interval from this presentation rather than catching up.
            m_deadline = now;
            return;
        }

        const auto coarseDeadline = m_deadline - kSpinMargin;
        if (now < coarseDeadline)
        {
#ifdef _WIN32
            if (m_timer != nullptr)
            {
                const auto wait100ns = std::chrono::duration_cast<
                    std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>>(
                        coarseDeadline - now).count();

                LARGE_INTEGER dueTime{};
                dueTime.QuadPart = -(std::max<LONGLONG>)(1, wait100ns);

                if (SetWaitableTimer(m_timer, &dueTime, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(m_timer, INFINITE);
                else
                    std::this_thread::sleep_until(coarseDeadline);
            }
            else
            {
                std::this_thread::sleep_until(coarseDeadline);
            }
#else
			std::this_thread::sleep_until(coarseDeadline);
#endif
        }

        // YieldProcessor is a CPU pause hint, not a scheduler yield. It keeps
        // the final sub-millisecond boundary precise without giving up a full
        // Windows scheduling quantum.
        while (Clock::now() < m_deadline)
#ifdef _WIN32
            YieldProcessor();
#else
			std::this_thread::yield();
#endif
    }

    void Resync()
    {
        m_frameRate = g_targetFrameRate;
        m_deadline = Clock::now();
    }

private:
#ifdef _WIN32
    HANDLE m_timer = nullptr;
#endif
    Clock::time_point m_deadline;
    int m_frameRate = 60;
};

FramePacer* s_framePacer = nullptr;
bool s_runningFrame = false;

void FlushTransitionFrame()
{
    // The previous game frame has already been presented. Drain outstanding
    // GPU work and leave that front-buffer image visible while the synchronous
    // world transition runs. This is the original lightweight desktop path:
    // no extra framebuffer allocation, copy, redraw, or swap.
    glFinish();
}

void RunGameFrame()
{
    if (s_runningFrame)
        return;

    s_runningFrame = true;
#ifdef CANE_MULTIPLAYER
    // Online the session reads the input, steps the world, plays the movies and paces the frames; this function draws.
    // (it may leave a frame by an exception, which the session answers with a new start of the level)
    struct FrameEnd { ~FrameEnd() { s_runningFrame = false; } } frameEnd;
    const bool fOnline = cane::coop::onlineEngineActive();
    const bool fBlind = fOnline && cane::coop::onlinePropHuntBlind();
#else
    constexpr bool fOnline = false, fBlind = false;
#endif

    // Retail leaves the movie queued while the outgoing wipe is visible.
    // Once the screen reaches black, play the movie before executing the
    // transition that replaces the current world.
    if (!fOnline && FCutscenePending() && g_wipe.wipes != WIPES_WipingOut)
    {
        ExecutePendingCutscenes();
    }

    if (g_transition.m_fPending != 0)
    {
		FlushTransitionFrame();
#if defined(CANE_SAFEHOUSE)
		ShLevelLoad(true);
#endif
		g_transition.Execute(file);
#if defined(CANE_SAFEHOUSE)
		ShLevelLoad(false);
		ShNoteLevel();
		ShFrameResync();
		ShDebugLevelChanged();
		ShCoopLevelChanged();
#else
		if (s_framePacer != nullptr)
			s_framePacer->Resync();
#endif
    }

    if (!fOnline && FCutscenePending() && g_wipe.wipes != WIPES_WipingOut)
    {
        ExecutePendingCutscenes();
    }

    static bool s_fF3WasDown = false;
	const bool fF3Down = g_fDeveloperDebugMode && g_gl.window != nullptr &&
        glfwGetKey(g_gl.window, GLFW_KEY_F3) == GLFW_PRESS;
    if (fF3Down && !s_fF3WasDown)
    {
        g_fDebugGuiOpen = !g_fDebugGuiOpen;

        int framebufferWidth = 0;
        int framebufferHeight = 0;
        glfwGetFramebufferSize(g_gl.window, &framebufferWidth, &framebufferHeight);
        FrameBufferSizeCallBack(g_gl.window, framebufferWidth, framebufferHeight);
    }
    s_fF3WasDown = fF3Down;

    g_sceneFbo = g_fMsaa ? g_gl.fboMSAA : g_gl.fbo;
    glBindFramebuffer(GL_FRAMEBUFFER, g_sceneFbo);

    glViewport(0, 0, g_gl.renderWidth, g_gl.renderHeight);
    glClearColor(rgbaSky.r, rgbaSky.g, rgbaSky.b, rgbaSky.a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    if (!fOnline)
        g_joy.Update(g_gl.window);
#if defined(CANE_SAFEHOUSE)
    if (!fOnline)
    {
    // Local co-op (safehouse/coop.h): the joining, the other players' pads, a Start from any of them.
    ShCoopUpdateInput(g_gl.window);
    // The debug menu (safehouse/debugmenu.h, Debug mode): F10 / R1+Select, its keys, the F keys; the game's input while
    // the menu or the free camera has it.
    ShUpdateDebugInput();
    // Skipping a cutscene (safehouse/skipcut.h): the hold and the hint, then the fast-forward to the scene's end.
    ShUpdateSkipCut(g_clock.dtReal);
    }
    const bool fSkipFast = !fOnline && g_psw != nullptr && FShSkipCutFastForward();
#else
    const bool fSkipFast = false;
#endif
    RenderMenuGui(g_psw);
#if defined(CANE_SAFEHOUSE)
    if (!fOnline && FShDebugHasInput())
        g_fDisableInput = true;   // (the mouse camera too)
#endif

#if defined(CANE_SAFEHOUSE)
    if (fSkipFast)
    {
        // Many game steps this frame (each 1/60 s of game time: ShClockFixedStep), no pad input, nothing drawn
        const JOY joySaved = g_joy;
        const auto tStart = std::chrono::steady_clock::now();
        do
        {
            for (int button = 0; button < BTN_MAX; ++button)
                g_joy.current[static_cast<JOY_BUTTON>(button)] = g_joy.previous[static_cast<JOY_BUTTON>(button)] = false;
            g_joy.x = g_joy.y = g_joy.x2 = g_joy.y2 = g_joy.uDeflect = g_joy.uDeflect2 = 0.0f;
            UpdateUi(&g_ui);
            UpdateGameState(g_clock.dt);
            SetupCm(g_pcm);
            OpenFrame();
            MarkClockTick(&g_clock);
            UpdateCodes();
            UpdateSw(g_psw, g_clock.dt);
        } while (FShSkipCutStep() && g_psw != nullptr &&
            std::chrono::steady_clock::now() - tStart < std::chrono::milliseconds(25));
        // (the pad's own input back, but not the rumble: one the steps started or stopped stays so, else its motors
        // would run on with nothing left to stop them)
        const RUMBLE rumble = g_joy.rumble;
        g_joy = joySaved;
        g_joy.rumble = rumble;
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }
    else
#endif
    if (g_psw != nullptr)
    {
#ifdef CANE_MULTIPLAYER
        if (fOnline)
            cane::coop::prepareOnlineFrame();
        else
#endif
        {
        UpdateUi(&g_ui);
        UpdateGameState(g_clock.dt);

        SetupCm(g_pcm);
        OpenFrame();
        MarkClockTick(&g_clock);
        UpdateCodes();
        UpdateSw(g_psw, g_clock.dt);
#if defined(CANE_SAFEHOUSE)
        ShUpdateDebugTools();   // (the debug menu's actions, noclip, infinite health)
        ShUpdateTextureDump();   // (--dump-textures DIR LEVEL, safehouse/texmod.h)
#endif
        }

#if defined(CANE_SAFEHOUSE)
        // (local co-op's split screen: every player's view into its own target, the HUD in each)
        const bool fCoopViews = !fOnline && FShCoopRenderViews();
#else
        const bool fCoopViews = false;
#endif
        if (fBlind)
        {
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        }
        if (g_fRenderModels == true && !fCoopViews && !fBlind)
        {
            RenderSw(g_psw, g_pcm);
            RenderUi(&g_ui);
            DrawSw(g_psw, g_pcm);
        }

        if (g_fRenderCollision == true && !fCoopViews && !fBlind)
		{
            DrawSwCollisionAll(g_pcm);
		}

		if (g_fRenderDialogTriggers == true && !fCoopViews)
			DrawSwDialogTriggers(g_pcm);

        if (!fCoopViews)
            DrawUi(&g_ui);
#if defined(CANE_SAFEHOUSE)
        if (!fOnline)
        {
        ShDrawSkipCut();
        ShDrawDebug();
        ShSpeedrunFrame();   // (safehouse/shadownet.h: speedrunner mode's end triggers, the submission's answer)
        ShDrawSpeedrun();
        }
#endif
    }
#if defined(CANE_SAFEHOUSE)
    DrawPcInputOverlays();   // (prompt_glyphs.h: the Controls page, the icon test strip)
#endif

    if (g_fMsaa)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_gl.fboMSAA);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gl.fbo);
        glBlitFramebuffer(0, 0, g_gl.renderWidth, g_gl.renderHeight,
            0, 0, g_gl.renderWidth, g_gl.renderHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(g_gl.presentX, g_gl.presentY, g_gl.presentWidth, g_gl.presentHeight);

	// Presentation is a hard OpenGL state boundary. World, shadow, particle,
	// and UI passes are allowed to use these states internally, but none of
	// them may influence the default-framebuffer clear or fullscreen composite.
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);

    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    {
#if defined(CANE_SAFEHOUSE)
        if (fOnline || !FShCoopPresent())   // (local co-op: the views, the shared bar, then the overlays)
#endif
#ifdef CANE_MULTIPLAYER
        if (!cane::coop::drawUpscaled(g_gl.fbc, g_gl.renderWidth, g_gl.renderHeight, g_gl.presentWidth, g_gl.presentHeight,
                                      g_gl.sao, g_outputGamma))
#endif
        {
        glScreenShader.Use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_gl.fbc);
        glBindVertexArray(g_gl.sao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        }

#ifdef CANE_MULTIPLAYER
        cane::coop::drawNameplates();
        cane::coop::finishOnlineFrame();
#endif
        ImGui::Render();
        GuiRendererRender(ImGui::GetDrawData());
    }
#ifdef CANE_MULTIPLAYER
    cane::coop::captureOnlineFrame();
    const auto tSwap = std::chrono::steady_clock::now();
#endif
    cane::gl::SwapBuffers(g_gl.window);
#ifdef CANE_MULTIPLAYER
    g_swapSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tSwap).count();
#endif
    if (!fOnline)
    {
#if defined(CANE_SAFEHOUSE)
    // (the cap and VSync as SafeHouse's other games: safehouse/frame.h)
    ShFrameEnd();
#else
    if (s_framePacer != nullptr)
        s_framePacer->Wait();
#endif
    }

    ++g_cframe;
#if defined(CANE_SAFEHOUSE)
    ShNoteFrame(static_cast<long>(g_cframe));
#endif
    s_runningFrame = false;
}

#ifdef _WIN32
WNDPROC s_glfwWindowProc = nullptr;
constexpr UINT kRunTrackedWindowFrame = WM_APP + 0x504;
std::atomic_bool s_windowTracking = false;
std::atomic_bool s_windowFrameThreadRunning = false;
HWND s_gameWindow = nullptr;
std::thread s_windowFrameThread;
int s_cutsceneNcDrag = HTNOWHERE;
POINT s_cutsceneNcDragStart{};
RECT s_cutsceneNcWindowStart{};

bool BeginCutsceneNonClientDrag(HWND hwnd, int hitTest)
{
	switch (hitTest)
	{
	case HTCAPTION:
	case HTLEFT:
	case HTRIGHT:
	case HTTOP:
	case HTTOPLEFT:
	case HTTOPRIGHT:
	case HTBOTTOM:
	case HTBOTTOMLEFT:
	case HTBOTTOMRIGHT:
		break;
	default:
		return false;
	}

	s_cutsceneNcDrag = hitTest;
	GetCursorPos(&s_cutsceneNcDragStart);
	GetWindowRect(hwnd, &s_cutsceneNcWindowStart);
	SetCapture(hwnd);
	return true;
}

void UpdateCutsceneNonClientDrag(HWND hwnd)
{
	if (s_cutsceneNcDrag == HTNOWHERE)
		return;

	POINT cursor{};
	GetCursorPos(&cursor);
	const int dx = cursor.x - s_cutsceneNcDragStart.x;
	const int dy = cursor.y - s_cutsceneNcDragStart.y;
	RECT rect = s_cutsceneNcWindowStart;

	if (s_cutsceneNcDrag == HTCAPTION)
	{
		OffsetRect(&rect, dx, dy);
	}
	else
	{
		if (s_cutsceneNcDrag == HTLEFT || s_cutsceneNcDrag == HTTOPLEFT ||
			s_cutsceneNcDrag == HTBOTTOMLEFT)
			rect.left += dx;
		if (s_cutsceneNcDrag == HTRIGHT || s_cutsceneNcDrag == HTTOPRIGHT ||
			s_cutsceneNcDrag == HTBOTTOMRIGHT)
			rect.right += dx;
		if (s_cutsceneNcDrag == HTTOP || s_cutsceneNcDrag == HTTOPLEFT ||
			s_cutsceneNcDrag == HTTOPRIGHT)
			rect.top += dy;
		if (s_cutsceneNcDrag == HTBOTTOM || s_cutsceneNcDrag == HTBOTTOMLEFT ||
			s_cutsceneNcDrag == HTBOTTOMRIGHT)
			rect.bottom += dy;

		constexpr int minimumWidth = 320;
		constexpr int minimumHeight = 240;
		if (rect.right - rect.left < minimumWidth)
		{
			if (s_cutsceneNcDrag == HTLEFT || s_cutsceneNcDrag == HTTOPLEFT ||
				s_cutsceneNcDrag == HTBOTTOMLEFT)
				rect.left = rect.right - minimumWidth;
			else
				rect.right = rect.left + minimumWidth;
		}
		if (rect.bottom - rect.top < minimumHeight)
		{
			if (s_cutsceneNcDrag == HTTOP || s_cutsceneNcDrag == HTTOPLEFT ||
				s_cutsceneNcDrag == HTTOPRIGHT)
				rect.top = rect.bottom - minimumHeight;
			else
				rect.bottom = rect.top + minimumHeight;
		}
	}

	SetWindowPos(hwnd, nullptr, rect.left, rect.top,
		rect.right - rect.left, rect.bottom - rect.top,
		SWP_NOACTIVATE | SWP_NOZORDER);
}

void EndCutsceneNonClientDrag(HWND hwnd)
{
	if (s_cutsceneNcDrag == HTNOWHERE)
		return;
	s_cutsceneNcDrag = HTNOWHERE;
	if (GetCapture() == hwnd)
		ReleaseCapture();
}

void WindowFrameThreadMain()
{
	while (s_windowFrameThreadRunning.load(std::memory_order_acquire))
	{
		if (s_windowTracking.load(std::memory_order_acquire) && s_gameWindow != nullptr)
		{
			DWORD_PTR result = 0;
			SendMessageTimeoutW(s_gameWindow, kRunTrackedWindowFrame, 0, 0,
				SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &result);
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
}

LRESULT CALLBACK LiveResizeWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	// DefWindowProc enters a modal tracking loop for caption dragging, resizing,
	// caption buttons, and the system menu. A movie is driven by the main thread,
	// so that loop freezes its video while XAudio continues independently. During
	// an FMV, handle these interactions without entering the modal loop.
	if (FCutscenePlaying())
	{
		if (message == WM_NCLBUTTONDOWN)
		{
			const int hitTest = static_cast<int>(wParam);
			if (BeginCutsceneNonClientDrag(hwnd, hitTest))
				return 0;
			if (hitTest == HTMINBUTTON)
			{
				ShowWindow(hwnd, SW_MINIMIZE);
				return 0;
			}
			if (hitTest == HTMAXBUTTON)
			{
				ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
				return 0;
			}
			if (hitTest == HTCLOSE)
			{
				PostMessageW(hwnd, WM_CLOSE, 0, 0);
				return 0;
			}
			// Do not pass any remaining caption presses (for example the window
			// icon) to DefWindowProc while an FMV is active; they can also start a
			// modal system-menu loop.
			return 0;
		}
		else if (message == WM_NCLBUTTONDBLCLK && wParam == HTCAPTION)
		{
			ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
			return 0;
		}
		else if (message == WM_NCRBUTTONDOWN || message == WM_NCRBUTTONUP ||
			message == WM_NCMBUTTONDOWN || message == WM_NCMBUTTONUP ||
			message == WM_NCXBUTTONDOWN || message == WM_NCXBUTTONUP ||
			message == WM_CONTEXTMENU)
		{
			// The native system menu is modal too. Suppress it only while a movie
			// is active so right-clicking or holding the caption cannot stop video.
			return 0;
		}
		else if (message == WM_MOUSEMOVE && s_cutsceneNcDrag != HTNOWHERE)
		{
			UpdateCutsceneNonClientDrag(hwnd);
			return 0;
		}
		else if (message == WM_LBUTTONUP && s_cutsceneNcDrag != HTNOWHERE)
		{
			EndCutsceneNonClientDrag(hwnd);
			return 0;
		}
		else if (message == WM_CAPTURECHANGED && s_cutsceneNcDrag != HTNOWHERE)
		{
			s_cutsceneNcDrag = HTNOWHERE;
		}
		else if (message == WM_CANCELMODE && s_cutsceneNcDrag != HTNOWHERE)
		{
			EndCutsceneNonClientDrag(hwnd);
			return 0;
		}
	}
	else if (s_cutsceneNcDrag != HTNOWHERE)
	{
		EndCutsceneNonClientDrag(hwnd);
	}

	// Any mouse hold in the non-client area can enter a private Windows tracking
	// loop before GLFW receives another event. Start pumping immediately instead
	// of waiting for WM_ENTERSIZEMOVE or WM_ENTERMENULOOP. This covers caption
	// buttons, title-bar dragging, and holding right-click before the system menu
	// is shown, while still letting GLFW's original procedure own the behavior.
	if (message == WM_NCLBUTTONDOWN ||
		message == WM_NCRBUTTONDOWN ||
		message == WM_NCMBUTTONDOWN)
	{
		s_windowTracking.store(true, std::memory_order_release);
		const LRESULT result = CallWindowProcW(s_glfwWindowProc, hwnd, message, wParam, lParam);
		s_windowTracking.store(false, std::memory_order_release);
		return result;
	}

    switch (message)
    {
        case WM_ENTERSIZEMOVE:
		case WM_ENTERMENULOOP:
		s_windowTracking.store(true, std::memory_order_release);
		break;

        case kRunTrackedWindowFrame:
        if (s_windowTracking.load(std::memory_order_acquire))
        {
            RunGameFrame();
            return 0;
        }
        break;

        case WM_EXITSIZEMOVE:
		case WM_EXITMENULOOP:
		s_windowTracking.store(false, std::memory_order_release);
		break;

        case WM_DESTROY:
		s_windowTracking.store(false, std::memory_order_release);
        break;
    }

    return CallWindowProcW(s_glfwWindowProc, hwnd, message, wParam, lParam);
}

void InstallLiveResizeWindowProc()
{
    HWND hwnd = glfwGetWin32Window(g_gl.window);
    if (hwnd == nullptr)
        return;

	HINSTANCE instance = GetModuleHandleW(nullptr);
	HICON largeIcon = static_cast<HICON>(LoadImageW(instance,
		MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
		GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
	HICON smallIcon = static_cast<HICON>(LoadImageW(instance,
		MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
		GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
	if (largeIcon != nullptr)
		SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon));
	if (smallIcon != nullptr)
		SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));

    s_glfwWindowProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(LiveResizeWindowProc));
	s_gameWindow = hwnd;
	s_windowFrameThreadRunning.store(true, std::memory_order_release);
	s_windowFrameThread = std::thread(WindowFrameThreadMain);
}

void ShutdownLiveResizeWindowProc()
{
	s_windowTracking.store(false, std::memory_order_release);
	s_windowFrameThreadRunning.store(false, std::memory_order_release);
	if (s_windowFrameThread.joinable())
		s_windowFrameThread.join();
}
#endif
}

#ifdef CANE_MULTIPLAYER
double g_swapSeconds = 0;
void DrawGameFrame() { RunGameFrame(); }
void HookGameWindow(bool fInstall)
{
#ifdef _WIN32
	if (fInstall)
		InstallLiveResizeWindowProc();
	else
		ShutdownLiveResizeWindowProc();
#else
	(void)fInstall;
#endif
}
#endif

int RunApplication(const std::vector<std::string>& arguments)
{
    InstallRuntimeErrorHandlers();
    try
    {
#if defined(CANE_SAFEHOUSE)
		// (SafeHouse: the music tools need no game data, musmod.h)
		if (const int musicResult = RunMusicTool(arguments); musicResult >= 0)
			return musicResult;
		// (SafeHouse: the mods' options, mods.h; a tool option runs instead of the game)
		std::vector<std::string> runtimeArguments = arguments;
#ifdef CANE_MULTIPLAYER
		// (--multiplayer, --session-control and the like; the options that need no game data answer here)
		if (const int result = cane::coop::takeMultiplayerArguments(runtimeArguments); result >= 0)
			return result;
#endif
		TakeModArguments(runtimeArguments);
		cane::ConfigureRuntime(runtimeArguments);
        RefreshContentPackage(cane::DataDirectory());
		if (const int toolResult = StartMods(); toolResult >= 0)
			return toolResult;
#ifdef CANE_MULTIPLAYER
		// (a session started by ThiefRush's launcher; -1: none, the game runs as always)
		if (const int result = cane::coop::runMultiplayer(); result >= 0)
			return result;
#endif
		ShSpeedrunInit();   // (safehouse/shadownet.h: the launcher's speedrunner mode)
		if (FShArgument("--gl-selftest"))
			return ShGlSelfTest();
#else
		cane::ConfigureRuntime(arguments);
        RefreshContentPackage(cane::DataDirectory());
#endif
        Startup();
		#ifdef _WIN32
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
		#endif
		FramePacer framePacer;
		s_framePacer = &framePacer;
#ifdef _WIN32
		InstallLiveResizeWindowProc();
#endif

		while (!glfwWindowShouldClose(g_gl.window) && fQuitGame != true)
		{
			RunGameFrame();
#if defined(CANE_SAFEHOUSE)
			ShUpdateTouchContext();
#endif
			glfwPollEvents();

		}
		s_framePacer = nullptr;

#ifdef _WIN32
		ShutdownLiveResizeWindowProc();
#endif

		if (g_psw != nullptr)
			DeleteWorld(g_psw);

		ShutdownSound();
		ShutdownControllerInput();
		FreeTvGL();
		g_gl.TerminateGL();
		return EXIT_SUCCESS;
	}
	// (after a fatal error the program ends here: the sound and video threads are still running, and returning would
	// destroy them joinable, which std::terminate()s)
	catch (const std::exception& exception)
	{
		ReportFatalRuntimeError(exception.what());
		std::fflush(nullptr);
		std::_Exit(EXIT_FAILURE);
	}
	catch (...)
	{
		ReportFatalRuntimeError("Unknown C++ exception");
		std::fflush(nullptr);
		std::_Exit(EXIT_FAILURE);
	}
}

#if defined(_WIN32) && defined(NDEBUG)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	return RunApplication(cane::Arguments(0, nullptr));
}
#else
int main(int argc, char* argv[])
{
	return RunApplication(cane::Arguments(argc, argv));
}
#endif

void Startup(bool fStartGame, bool fVisible)
{
	// Debug mode is intentionally sampled once. Editing the INI while running
	// takes effect only after restarting the program.
	LoadDebugModeSetting();
    g_gl.InitGL(fVisible);
    StartupControllerInput();
    cane::gl::SwapInterval(g_fVsync ? 1 : 0);

    std::cout << "Sly Cooper 2002 Sony Computer Entertainment America & Sucker Punch Productions\n";
    SetPhase(PHASE_Startup);

    StartupClock();
    StartupBrx();
    StartupScreen();
    StartupUi();
    StartupFrame();
    StartupTarget();
    StartupJmt();
    StartupPipe();
    StartupHide();
    StartupSaveData(&g_saveData);
    if (fStartGame)
        StartupGame();
    else
        UnloadGame();
    StartupSound();
    StartupCodes();
}

bool fQuitGame;
