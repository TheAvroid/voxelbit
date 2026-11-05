#pragma once
// ---------------------------------------------------------------------------
// remoteinput.h -- THE PLAYER FROM ELSEWHERE (the native port, 2026-11-04: "the rented vast machine should play just
// like the local"): a headless game (--headless-stream) takes its keyboard and mouse over TCP from the client on the
// player's own PC (engine/tools/vast/play.py), which shows the low-latency video and captures the input. The events go
// into the game exactly as GLFW's would -- onKeyEvent / onMouseEvent, mouse look from the relative motion -- drained at
// the frame's start (ForestApp::drainRemoteInput).
//
// THE WIRE: 12-byte little-endian messages, client -> server: u8 type, u8 flags (GLFW mods), u16 code, i32 a, i32 b.
//   1 key down / 2 key up / 10 key repeat   code = GLFW key
//   3 mouse moved, relative                  a, b = dx, dy in the client's pixels (mouse look)
//   7 mouse at                               a, b = x, y in 1/65535ths of the picture (menus)
//   4 button down / 5 button up              code = GLFW button (0 left, 1 right, 2 middle)
//   6 wheel                                  a, b = dx, dy x 100
//   8 character                              code unused, a = UTF-32 codepoint
//   9 hello                                  the first message; 32 bytes of key follow (V2_REMOTE_KEY, zero-padded)
// server -> client: 16-byte messages: u8 type, 3 pad, i32 a, b, c
//   1 welcome                                a, b = the video's width, height; c = its frames a second
//   2 the mouse is the game's                a = 1 looking (lock the pointer, send relative motion), 0 free
// One player at a time; another connection waits. A dropped one lets go of every key and button it held.
// ---------------------------------------------------------------------------
#include "Utils/UI/InputTypes.h"

#include <GLFW/glfw3.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace v2 {

struct RemoteMsg {
    uint8_t type = 0, flags = 0;
    uint16_t code = 0;
    int32_t a = 0, b = 0;
};
static_assert(sizeof(RemoteMsg) == 12, "the wire's message is 12 bytes");
enum : uint8_t { kRmKeyDown = 1, kRmKeyUp = 2, kRmMouseRel = 3, kRmButtonDown = 4, kRmButtonUp = 5, kRmWheel = 6,
                 kRmMouseAbs = 7, kRmChar = 8, kRmHello = 9, kRmKeyRepeat = 10,
                 kRmLetGo = 100 };   // (not on the wire: the connection went -- every held key and button released)

class RemoteInput {
  public:
    ~RemoteInput() { stop(); }
    // listen on `port` (all interfaces); `key`: what the client must say first ("" = anyone)
    bool start(int port, const std::string &key);
    void stop();
    std::vector<RemoteMsg> drain();   // everything since the last drain, in order
    bool connected() const { return client_.load() >= 0; }
    void setWelcome(int w, int h, int fps) { welcome_[0] = w, welcome_[1] = h, welcome_[2] = fps; }
    void sendLooking(bool on);        // tell the client whether the game holds the mouse
    int port() const { return port_; }

  private:
    void loop();
    void sendRaw(uint8_t type, int32_t a, int32_t b = 0, int32_t c = 0);
    int port_ = 0, listen_ = -1;
    std::atomic<int> client_{-1};
    std::string key_;
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::mutex mu_, sendMu_;
    std::vector<RemoteMsg> q_;
    int welcome_[3] = {0, 0, 0};
    int lookingSent_ = -1;
};

// GLFW's key -> Falcor's (Falcor's Window.cpp glfwToFalcorKey, copied verbatim: the remote keys must map exactly as a
// local window's do)
inline Falcor::Input::Key glfwKeyToFalcor(int glfwKey)
{
    static_assert(GLFW_KEY_ESCAPE == 256, "GLFW_KEY_ESCAPE is expected to be 256");
    static_assert((uint32_t)Falcor::Input::Key::Escape >= 256, "Falcor::Input::Key::Escape is expected to be at least 256");

    if (glfwKey < GLFW_KEY_ESCAPE)
    {
        // Printable keys are expected to have the same value
        return (Falcor::Input::Key)glfwKey;
    }

    switch (glfwKey)
    {
    case GLFW_KEY_ESCAPE:
        return Falcor::Input::Key::Escape;
    case GLFW_KEY_ENTER:
        return Falcor::Input::Key::Enter;
    case GLFW_KEY_TAB:
        return Falcor::Input::Key::Tab;
    case GLFW_KEY_BACKSPACE:
        return Falcor::Input::Key::Backspace;
    case GLFW_KEY_INSERT:
        return Falcor::Input::Key::Insert;
    case GLFW_KEY_DELETE:
        return Falcor::Input::Key::Del;
    case GLFW_KEY_RIGHT:
        return Falcor::Input::Key::Right;
    case GLFW_KEY_LEFT:
        return Falcor::Input::Key::Left;
    case GLFW_KEY_DOWN:
        return Falcor::Input::Key::Down;
    case GLFW_KEY_UP:
        return Falcor::Input::Key::Up;
    case GLFW_KEY_PAGE_UP:
        return Falcor::Input::Key::PageUp;
    case GLFW_KEY_PAGE_DOWN:
        return Falcor::Input::Key::PageDown;
    case GLFW_KEY_HOME:
        return Falcor::Input::Key::Home;
    case GLFW_KEY_END:
        return Falcor::Input::Key::End;
    case GLFW_KEY_CAPS_LOCK:
        return Falcor::Input::Key::CapsLock;
    case GLFW_KEY_SCROLL_LOCK:
        return Falcor::Input::Key::ScrollLock;
    case GLFW_KEY_NUM_LOCK:
        return Falcor::Input::Key::NumLock;
    case GLFW_KEY_PRINT_SCREEN:
        return Falcor::Input::Key::PrintScreen;
    case GLFW_KEY_PAUSE:
        return Falcor::Input::Key::Pause;
    case GLFW_KEY_F1:
        return Falcor::Input::Key::F1;
    case GLFW_KEY_F2:
        return Falcor::Input::Key::F2;
    case GLFW_KEY_F3:
        return Falcor::Input::Key::F3;
    case GLFW_KEY_F4:
        return Falcor::Input::Key::F4;
    case GLFW_KEY_F5:
        return Falcor::Input::Key::F5;
    case GLFW_KEY_F6:
        return Falcor::Input::Key::F6;
    case GLFW_KEY_F7:
        return Falcor::Input::Key::F7;
    case GLFW_KEY_F8:
        return Falcor::Input::Key::F8;
    case GLFW_KEY_F9:
        return Falcor::Input::Key::F9;
    case GLFW_KEY_F10:
        return Falcor::Input::Key::F10;
    case GLFW_KEY_F11:
        return Falcor::Input::Key::F11;
    case GLFW_KEY_F12:
        return Falcor::Input::Key::F12;
    case GLFW_KEY_KP_0:
        return Falcor::Input::Key::Keypad0;
    case GLFW_KEY_KP_1:
        return Falcor::Input::Key::Keypad1;
    case GLFW_KEY_KP_2:
        return Falcor::Input::Key::Keypad2;
    case GLFW_KEY_KP_3:
        return Falcor::Input::Key::Keypad3;
    case GLFW_KEY_KP_4:
        return Falcor::Input::Key::Keypad4;
    case GLFW_KEY_KP_5:
        return Falcor::Input::Key::Keypad5;
    case GLFW_KEY_KP_6:
        return Falcor::Input::Key::Keypad6;
    case GLFW_KEY_KP_7:
        return Falcor::Input::Key::Keypad7;
    case GLFW_KEY_KP_8:
        return Falcor::Input::Key::Keypad8;
    case GLFW_KEY_KP_9:
        return Falcor::Input::Key::Keypad9;
    case GLFW_KEY_KP_DECIMAL:
        return Falcor::Input::Key::KeypadDel;
    case GLFW_KEY_KP_DIVIDE:
        return Falcor::Input::Key::KeypadDivide;
    case GLFW_KEY_KP_MULTIPLY:
        return Falcor::Input::Key::KeypadMultiply;
    case GLFW_KEY_KP_SUBTRACT:
        return Falcor::Input::Key::KeypadSubtract;
    case GLFW_KEY_KP_ADD:
        return Falcor::Input::Key::KeypadAdd;
    case GLFW_KEY_KP_ENTER:
        return Falcor::Input::Key::KeypadEnter;
    case GLFW_KEY_KP_EQUAL:
        return Falcor::Input::Key::KeypadEqual;
    case GLFW_KEY_LEFT_SHIFT:
        return Falcor::Input::Key::LeftShift;
    case GLFW_KEY_LEFT_CONTROL:
        return Falcor::Input::Key::LeftControl;
    case GLFW_KEY_LEFT_ALT:
        return Falcor::Input::Key::LeftAlt;
    case GLFW_KEY_LEFT_SUPER:
        return Falcor::Input::Key::LeftSuper;
    case GLFW_KEY_RIGHT_SHIFT:
        return Falcor::Input::Key::RightShift;
    case GLFW_KEY_RIGHT_CONTROL:
        return Falcor::Input::Key::RightControl;
    case GLFW_KEY_RIGHT_ALT:
        return Falcor::Input::Key::RightAlt;
    case GLFW_KEY_RIGHT_SUPER:
        return Falcor::Input::Key::RightSuper;
    case GLFW_KEY_MENU:
        return Falcor::Input::Key::Menu;
    default:
        return Falcor::Input::Key::Unknown;
    }
}

// ...and its modifiers (Window.cpp getModifierFlags)
inline Falcor::Input::ModifierFlags glfwModsToFalcor(int m) {
    Falcor::Input::ModifierFlags f = Falcor::Input::ModifierFlags::None;
    if (m & GLFW_MOD_ALT) f |= Falcor::Input::ModifierFlags::Alt;
    if (m & GLFW_MOD_CONTROL) f |= Falcor::Input::ModifierFlags::Ctrl;
    if (m & GLFW_MOD_SHIFT) f |= Falcor::Input::ModifierFlags::Shift;
    return f;
}

}  // namespace v2
