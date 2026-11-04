// ---------------------------------------------------------------------------
// glfwwin.h -- the game window's cursor, focus and placement on Linux, through GLFW (the native port, 2026-11-04).
//
// On Windows these are Win32 calls on the HWND Falcor exposes (and a subclassed window procedure for the cursor
// shape). On Linux that HWND is an X11 window id, and there is no WM_SETCURSOR to answer -- but GLFW made the
// window, every function of it is exported from libFalcor.so, and Falcor's Window::getGLFWWindow (fork patch 20)
// hands the window over. GLFW owns the cursor shape per window, so nothing has to be hooked.
//
// THE LOOK, ON LINUX, IS GLFW's DISABLED CURSOR: hidden, confined, and reporting unbounded positions (raw motion
// when the server supports it -- unaccelerated, as a game wants). applyMouseLook still measures the cursor against
// the middle of the window and puts it back there each frame; in this mode that "warp" moves a virtual position,
// so nothing visible jumps.
// ---------------------------------------------------------------------------
#pragma once

#ifndef _WIN32

#include "Core/Window.h"
#include <GLFW/glfw3.h>

namespace v2::glfwwin {

inline GLFWwindow *of(Falcor::Window *w) { return w ? w->getGLFWWindow() : nullptr; }

inline bool minimized(GLFWwindow *g) { return g && glfwGetWindowAttrib(g, GLFW_ICONIFIED) == GLFW_TRUE; }
inline bool focused(GLFWwindow *g) { return g && glfwGetWindowAttrib(g, GLFW_FOCUSED) == GLFW_TRUE; }

enum class Pointer { Arrow, Cross, Hidden };

// The pointer over the window while the mouse is free (menus, the map, the T box)
inline void setPointer(GLFWwindow *g, Pointer p) {
    if (!g) return;
    static GLFWcursor *cross = glfwCreateStandardCursor(GLFW_CROSSHAIR_CURSOR);
    if (p == Pointer::Hidden) {
        glfwSetInputMode(g, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
        return;
    }
    glfwSetInputMode(g, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glfwSetCursor(g, p == Pointer::Cross ? cross : nullptr);   // (nullptr: the default arrow)
}

// The look's capture: on, the pointer is gone and confined; off, it is back as it was
inline void capture(GLFWwindow *g, bool on) {
    if (!g) return;
    glfwSetInputMode(g, GLFW_CURSOR, on ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(g, GLFW_RAW_MOUSE_MOTION, on ? GLFW_TRUE : GLFW_FALSE);
}

// The client area's size and the pointer within it, in the same (screen) units
inline bool clientSize(GLFWwindow *g, int *w, int *h) {
    if (!g) return false;
    glfwGetWindowSize(g, w, h);
    return *w > 0 && *h > 0;
}
inline void cursor(GLFWwindow *g, double *x, double *y) { glfwGetCursorPos(g, x, y); }
inline void setCursor(GLFWwindow *g, double x, double y) { glfwSetCursorPos(g, x, y); }

}  // namespace v2::glfwwin

#endif  // !_WIN32
