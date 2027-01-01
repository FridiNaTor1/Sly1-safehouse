#pragma once
// SafeHouse builds only (CANE_SAFEHOUSE): does this GPU draw the scene right? (Android on Vulkan; elsewhere with
// SLY1_GPUCHECK=1). Phones' Vulkan drivers fail in silence: the game runs, is heard, and its picture stays black.
//
// ShGpuCheck, once at the renderer's start: a small scene with a known result through the scene's own path (the glob
// program, its storage and uniform buffers, the per-draw records, the depth buffer, the present's program), read back.
// Right: nothing changes. Wrong: the next safer path, and the scene again, until one is right:
//   1  the lighting cache written by a compute stage instead of the vertex stage (glob.vert CANE_CACHEREAD)
//   2  no lighting cache (CANE_NOVTXSTORE)
//   3  every render pass stores its attachments
//   4  the per-frame records through glBufferSubData instead of persistent mappings
// A GPU without storage writes in the vertex stage is at 1, or 2, from the start.
// (3 and 4 cost speed: when they do not help either, they are taken back.)
// The log says what came out and which path was taken. SLY1_GPUCHECK=0: not done; SLY1_GPUCHECK_FAIL=N: the first N
// paths count as wrong (a test of the steps).
void ShGpuCheck();
// A few times in the first minutes, after a presented frame: whether the scene and the window's picture are black, into
// the log (a report of a black screen then tells which of the two it is).
void ShPictureLog();
