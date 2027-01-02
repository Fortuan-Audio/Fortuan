// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native tests: Skia's GPU backend without a display (docs/native-ui/benchmark.md, "The GPU backend on Linux").
#pragma once
#ifdef FN_BENCH_GL  // cmake -DFN_BENCH_GL=ON: --gpu 1 draws with Skia's GPU backend (Ganesh, OpenGL over EGL; Mesa's llvmpipe does)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"

namespace {
// A GPU context without a window or a display. What it measures: the UI thread's work for the GPU backend (recording the
// drawing, and in the flush the path masks, text atlases and uploads), which is the same code on the Mac's Metal. What it
// does not: the GPU's own time, llvmpipe computes the pixels on the CPU.
sk_sp<GrDirectContext> makeGpu() {
  EGLDisplay d = EGL_NO_DISPLAY;
  if (auto get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT")) d = get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  if (d == EGL_NO_DISPLAY) d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return nullptr;
  const EGLint want[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_STENCIL_SIZE, 8, EGL_NONE};
  EGLConfig cfg;
  EGLint n = 0;
  if (!eglChooseConfig(d, want, &cfg, 1, &n) || n < 1 || !eglBindAPI(EGL_OPENGL_ES_API)) return nullptr;
  const EGLint ver[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ver);
  const EGLint pb[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
  EGLSurface s = eglCreatePbufferSurface(d, cfg, pb);
  if (c == EGL_NO_CONTEXT || !eglMakeCurrent(d, s, s, c)) return nullptr;
  auto gl = GrGLMakeAssembledInterface(nullptr, [](void*, const char* name) { return eglGetProcAddress(name); });
  return gl ? GrDirectContexts::MakeGL(gl) : nullptr;
}
}  // namespace
#endif
