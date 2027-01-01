// SafeHouse builds only (CANE_SAFEHOUSE): see gpucheck.h.
//
// The scene, 64 x 64 pixels in four columns, all in front of a camera that maps x and y straight to clip space:
//   0  a one-way quad in its vertex colour, with a red quad behind it drawn later (the depth test hides it)
//   1  a three-way quad lit by one directional light, TRLK_Relight (its lighting goes into the cache)
//   2  the same, TRLK_Dynamic (lit from the active-light list, no cache)
//   3  column 1's geometry again in the next render pass, TRLK_Baked (its lighting comes from the cache)
// The present's program then draws it into a second target, which is read back. The expected colours follow glob.vert
// (AddDirectionLight, ProcessGlobLighting) and glob.frag (DrawOneWay, DrawThreeWay) for the values below.
#include "gpucheck.h"
#include "../gl.h"
#include "../glshaders.h"
#include "../glob.h"
#include "../light.h"
#include <safehouse/vulkan/vk_game.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <vector>

namespace
{
constexpr int kDim = 64;
constexpr int kColumns = 4;
constexpr int kTolerance = 4;   // per channel, of 255
const glm::vec4 kVertexColor(0.25f, 0.5f, 0.75f, 1.0f);

// The colours of column 0 and of the lit columns.
std::array<int, 3> Expected(bool fLit)
{
	glm::vec3 rgb(kVertexColor);
	if (fLit)
	{
		// N.L = 1: the curve f + f^3 gives 2; each ramp 0.1 * 2; the world's own shadow and midtone 0.1
		const glm::vec3 light = glm::vec3(1.0f, 0.5f, 0.25f) * 0.2f;
		const float ambientLeft = 1.0f - light.r;
		const float midtone = std::min(0.1f + 0.2f, ambientLeft);
		const float shadow = std::min(ambientLeft - midtone, 0.1f + 0.2f);
		const float base = (kVertexColor.r + kVertexColor.g + kVertexColor.b) * 0.3333333f;
		rgb = glm::vec3(shadow * base) + midtone * glm::vec3(kVertexColor) + light * base;
	}
	std::array<int, 3> out{};
	for (int i = 0; i < 3; ++i)
		out[i] = static_cast<int>(std::clamp(rgb[i], 0.0f, 1.0f) * 255.0f + 0.5f);
	return out;
}

struct TARGET
{
	GLuint fbo = 0, tex = 0, rbo = 0;
	void Create(bool fDepth)
	{
		glGenTextures(1, &tex);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kDim, kDim, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glGenFramebuffers(1, &fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
		if (fDepth)
		{
			glGenRenderbuffers(1, &rbo);
			glBindRenderbuffer(GL_RENDERBUFFER, rbo);
			glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, kDim, kDim);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rbo);
			glBindRenderbuffer(GL_RENDERBUFFER, 0);
		}
	}
	void Delete()
	{
		glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &tex);
		if (rbo)
			glDeleteRenderbuffers(1, &rbo);
	}
};

GLuint StorageBuffer(GLuint binding, const void* pv, size_t cb)
{
	GLuint buffer = 0;
	glGenBuffers(1, &buffer);
	glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
	glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(cb), pv, GL_DYNAMIC_DRAW);
	glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buffer);
	return buffer;
}

void DrawQuad(int iquad, int rko, int trlk)
{
	ROGL ro{};
	ro.model = glm::mat4(1.0f);
	ro.uAlpha = 1.0f;
	ro.darken = 1.0f;
	ro.sRadius = 4.0f;
	ro.trlk = trlk;
	DRAWGL draw{};
	draw.iro = AppendArrayStream(&ropStream, &ro, sizeof(ro));
	draw.rko = rko;
	draw.projectedVolumeColor = glm::vec4(1.0f);
	const int idraw = AppendArrayStream(&drawStream, &draw, sizeof(draw));
	if (rko == 1 && trlk == TRLK_Relight)
		cane::vkgame::FillCache(glGlobShader.ID, iquad * 4, 4, static_cast<unsigned>(idraw));   // (as DrawGlob)
	glDrawElementsInstancedBaseVertexBaseInstance(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr, 1, iquad * 4,
		static_cast<GLuint>(idraw));
}

// The scene drawn and compared: "" when it is right, else what is wrong.
std::string DrawAndCompare()
{
	TARGET scene, present;
	scene.Create(true);
	present.Create(false);

	// (quads: column 0 near, column 0 far, column 1, column 2; column 3 is column 1 moved)
	std::vector<VERTICE> avertice;
	const auto quad = [&avertice](int column, float z, const glm::vec4& color)
	{
		const float x0 = -1.0f + 2.0f * column / kColumns, x1 = x0 + 2.0f / kColumns;
		const glm::vec2 apos[4] = { { x0, -1.0f }, { x1, -1.0f }, { x1, 1.0f }, { x0, 1.0f } };
		for (const glm::vec2& pos : apos)
		{
			VERTICE vertice{};
			vertice.pos = glm::vec3(pos, z);
			vertice.normal = glm::vec3(0.0f, 0.0f, 1.0f);
			vertice.color = color;
			avertice.push_back(vertice);
		}
	};
	quad(0, 0.0f, kVertexColor);
	quad(0, 0.5f, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	quad(1, 0.0f, kVertexColor);
	quad(2, 0.0f, kVertexColor);
	const uint32_t aindex[6] = { 0, 1, 2, 0, 2, 3 };

	GLuint vao = 0, vbo = 0, ebo = 0;
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(avertice.size() * sizeof(VERTICE)), avertice.data(), GL_STATIC_DRAW);
	glGenBuffers(1, &ebo);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(aindex), aindex, GL_STATIC_DRAW);
	// (glob.cpp's vertex layout, so the pipeline made here is the scene's own)
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VERTICE), (void*)offsetof(VERTICE, pos));
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(VERTICE), (void*)offsetof(VERTICE, normal));
	glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(VERTICE), (void*)offsetof(VERTICE, color));
	glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(VERTICE), (void*)offsetof(VERTICE, uv));
	glVertexAttribIPointer(4, 4, GL_UNSIGNED_INT, sizeof(VERTICE), (void*)offsetof(VERTICE, boneIndices));
	glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(VERTICE), (void*)offsetof(VERTICE, boneWeights));
	for (GLuint i = 0; i < 6; ++i)
		glEnableVertexAttribArray(i);
	BindDrawIndexAttribute();

	struct { int numLights; int pad[3]; LIGHTBLK light; } lights{};
	lights.numLights = 1;
	lights.light.lightk = LIGHTK_Direction;
	lights.light.fActive = 1;
	lights.light.dir = glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
	lights.light.color = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f);
	lights.light.ru = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
	static ACTIVELIGHTS active;
	active = ACTIVELIGHTS{};
	active.numStaticLights = 1;
	const std::array<uint32_t, 128> zero{};   // (no shadows)
	const std::array<float, 12 * 16> cache{};
	const CMGL cm{ glm::mat4(1.0f), glm::vec4(0.0f, 0.0f, -1.0f, 1.0f) };

	AdvanceFrameStreams();
	BeginFrameArrayStream(&ropStream, 16);
	BeginFrameArrayStream(&drawStream, 16);
	const GLuint abuffer[] = {
		StorageBuffer(2, &lights, sizeof(lights)), StorageBuffer(3, &active, sizeof(active)),
		StorageBuffer(4, zero.data(), sizeof(zero)), StorageBuffer(5, zero.data(), sizeof(zero)),
		StorageBuffer(7, cache.data(), sizeof(cache)) };
	GLuint camera = 0;
	glGenBuffers(1, &camera);
	glBindBuffer(GL_UNIFORM_BUFFER, camera);
	glBufferData(GL_UNIFORM_BUFFER, sizeof(cm), &cm, GL_DYNAMIC_DRAW);
	glBindBufferBase(GL_UNIFORM_BUFFER, 0, camera);

	glGlobShader.Use();
	glUniform1f(glslLsmShadow, 0.1f);
	glUniform1f(glslLsmDiffuse, 0.1f);
	glUniform1i(glslFogType, 0);
	for (int unit = 2; unit >= 0; --unit)
	{
		glActiveTexture(GL_TEXTURE0 + unit);
		glBindTexture(GL_TEXTURE_2D, whiteTex);
	}

	glBindFramebuffer(GL_FRAMEBUFFER, scene.fbo);
	glViewport(0, 0, kDim, kDim);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	DrawQuad(0, 0, 0);
	DrawQuad(1, 0, 0);
	DrawQuad(2, 1, TRLK_Relight);
	DrawQuad(3, 1, TRLK_Dynamic);
	glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

	// (the next pass on the target keeps what the first drew; the cached quad moved by two columns)
	glBindFramebuffer(GL_FRAMEBUFFER, present.fbo);
	glClear(GL_COLOR_BUFFER_BIT);
	glBindFramebuffer(GL_FRAMEBUFFER, scene.fbo);
	const CMGL cmMoved{ glm::translate(glm::mat4(1.0f), glm::vec3(4.0f / kColumns, 0.0f, 0.0f)), cm.cameraPos };
	GLuint cameraMoved = 0;
	glGenBuffers(1, &cameraMoved);
	glBindBuffer(GL_UNIFORM_BUFFER, cameraMoved);
	glBufferData(GL_UNIFORM_BUFFER, sizeof(cmMoved), &cmMoved, GL_DYNAMIC_DRAW);
	glBindBufferBase(GL_UNIFORM_BUFFER, 0, cameraMoved);
	DrawQuad(2, 1, TRLK_Baked);

	glBindFramebuffer(GL_FRAMEBUFFER, present.fbo);
	glDisable(GL_DEPTH_TEST);
	glScreenShader.Use();
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, scene.tex);
	glBindVertexArray(g_gl.sao);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	std::vector<uint8_t> apixel[2];
	const auto read = [](GLuint fbo, std::vector<uint8_t>& a)
	{
		a.assign(static_cast<size_t>(kDim) * kDim * 4, 0);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glReadPixels(0, 0, kDim, kDim, GL_RGBA, GL_UNSIGNED_BYTE, a.data());
	};
	read(present.fbo, apixel[0]);

	// (outputGamma 1 unless the player set one: then only the scene's own target has the expected colours)
	std::string wrong;
	const auto compare = [&wrong](const std::vector<uint8_t>& a, const char* szTarget)
	{
		static const char* const aszColumn[kColumns] = { "plain", "lit", "lit without the cache", "lit from the cache" };
		for (int column = 0; column < kColumns; ++column)
		{
			const std::array<int, 3> want = Expected(column != 0);
			const int x = kDim * column / kColumns + kDim / kColumns / 2;
			for (const int y : { 4, kDim / 2, kDim - 5 })
			{
				const uint8_t* p = &a[(static_cast<size_t>(y) * kDim + x) * 4];
				if (std::abs(p[0] - want[0]) <= kTolerance && std::abs(p[1] - want[1]) <= kTolerance &&
					std::abs(p[2] - want[2]) <= kTolerance)
					continue;
				char sz[160];
				std::snprintf(sz, sizeof(sz), "%s%s %s %d,%d,%d not %d,%d,%d", wrong.empty() ? "" : "; ", szTarget, aszColumn[column],
					p[0], p[1], p[2], want[0], want[1], want[2]);
				wrong += sz;
				break;
			}
		}
	};
	if (g_outputGamma == 1.0f)
		compare(apixel[0], "presented");
	if (!wrong.empty() || g_outputGamma != 1.0f)
	{
		read(scene.fbo, apixel[1]);
		compare(apixel[1], "drawn");
	}

	for (const GLuint binding : { 2u, 3u, 4u, 5u, 7u })
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, 0);
	glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
	glBindBufferBase(GL_UNIFORM_BUFFER, 0, cmUBO);
	glDeleteBuffers(static_cast<GLsizei>(std::size(abuffer)), abuffer);
	glDeleteBuffers(1, &camera);
	glDeleteBuffers(1, &cameraMoved);
	glBindVertexArray(0);
	glDeleteVertexArrays(1, &vao);
	glDeleteBuffers(1, &vbo);
	glDeleteBuffers(1, &ebo);
	scene.Delete();
	present.Delete();
	for (int unit = 2; unit >= 0; --unit)
	{
		glActiveTexture(GL_TEXTURE0 + unit);
		glBindTexture(GL_TEXTURE_2D, 0);
	}
	return wrong;
}

// On by default on Android; the switch turns it on elsewhere, or off.
bool FCheck()
{
	if (!cane::vkgame::Active())
		return false;
	if (const char* sz = std::getenv("SLY1_GPUCHECK"); sz != nullptr && *sz)
		return std::atoi(sz) != 0;
#if defined(__ANDROID__)
	return true;
#else
	return false;
#endif
}
}

void ShGpuCheck()
{
	if (!FCheck())
		return;
	const auto tStart = std::chrono::steady_clock::now();
	const char* szFail = std::getenv("SLY1_GPUCHECK_FAIL");
	const int cfail = szFail != nullptr ? std::atoi(szFail) : 0;
	GLint aviewport[4] = {};
	glGetIntegerv(GL_VIEWPORT, aviewport);
	static const char* const aszPath[] = { "as usual", "the lighting cache from a compute stage", "no lighting cache",
		"every pass stored", "records without persistent mappings" };
	for (int path = 0; path < 5; ++path)
	{
		if ((path == 1 || path == 2) && !cane::vkgame::DropVertexStores(glGlobShader.ID, path == 1))
			continue;
		if (path == 3)
			cane::vkgame::StoreAlways(true);
		if (path == 4)
			SetPersistentStreams(false);
		std::string wrong = DrawAndCompare();
		if (path < cfail)
			wrong += wrong.empty() ? "(SLY1_GPUCHECK_FAIL)" : " (SLY1_GPUCHECK_FAIL)";
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
		std::printf("GPU check: %s (path: %s, %.0f ms)%s%s\n", wrong.empty() ? "the scene is drawn right" : "WRONG", aszPath[path], ms,
			wrong.empty() ? "" : ": ", wrong.c_str());
		if (wrong.empty())
			break;
		if (path == 4)
		{
			// (none helps: the slow steps would only cost speed)
			cane::vkgame::StoreAlways(false);
			SetPersistentStreams(true);
			std::printf("GPU check: no path draws the scene right; the game goes on with \"%s\"\n", aszPath[2]);
		}
	}
	g_fCacheFill = cane::vkgame::CacheFilled(glGlobShader.ID);
	std::fflush(stdout);
	// (the renderer's start as it was: the world's load sets the rest)
	glGlobShader.Use();
	glUniform1f(glslLsmShadow, 0.0f);
	glUniform1f(glslLsmDiffuse, 0.0f);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(aviewport[0], aviewport[1], aviewport[2], aviewport[3]);
	glActiveTexture(GL_TEXTURE0);
}

void ShPictureLog()
{
	static const bool s_fOn = FCheck();
	static const double s_atime[] = { 4.0, 15.0, 40.0, 90.0 };
	static size_t s_itime = 0;
	if (!s_fOn || s_itime >= std::size(s_atime) || glfwGetTime() < s_atime[s_itime])
		return;
	// (one line for all the times that have passed: the first frames may come late)
	do
		++s_itime;
	while (s_itime < std::size(s_atime) && glfwGetTime() >= s_atime[s_itime]);
	const auto szPicture = [](int picture) { return picture > 0 ? "has a picture" : picture == 0 ? "is black" : "cannot be read"; };
	std::printf("Picture after %.0f s: the scene %s, the window %s\n", glfwGetTime(), szPicture(cane::vkgame::Picture(g_gl.fbo)),
		szPicture(cane::vkgame::Picture(0)));
	std::fflush(stdout);
}
