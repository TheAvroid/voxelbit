// ---------------------------------------------------------------------------
// keybinds.h -- the keys a player can rebind, and the list the 3D menu shows.
//
// (user 2026-10-07: "let the player hover over the action text on the keybind
// menu ... then the player can select the text, and type a new button to reset
// the keybind", and "seperate the dev keybinds from the player keybinds".)
//
// TWELVE ACTIONS ARE REBINDABLE -- the single keys. The mouse lines, w a s d,
// shift+wheel, x + wheel, ctrl+g, tab (hold -- read straight off the OS, see
// tabHeld) and esc stay as they are, and say so by having a fixed key in the
// table below. Options::binds holds a player's choice (0 = the default), saved as
// "bind_<name> <key>" in the settings file; ForestApp::bindKey / bindHit / bindDown
// are how every handler reads them.
//
// THE LIST IS DRAWN BY THE TONE MAP from gKeyText (Tonemap.cs.slang, pad0 = 5), a
// byte a character in kKeyCharset's order -- tools/keylist_table.py builds the
// shader's font from that same string, so rerun it if a character is added.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <string>

#include "Utils/UI/InputTypes.h"

namespace v2 {

// THE FRAME CAP PANEL is up -- [Y] (kBindSettings) toggles it (user 2026-10-07: "give
// me a cap setting on a 2d setting on the y button. thats all that should be there").
// A flag out here rather than a ForestApp member so it could go into a running game;
// see ForestApp::setCapPanelOpen (platform/app_capture.cpp).
extern bool gCapPanelOpen;
extern bool gSrvPanelOpen;   // ([M]'s server panel, ui.bat only -- platform/app_capture.cpp setServerPanelOpen)
// THE PLAYER'S OWN ROOM (test.bat's ESC -- world/world_level.cpp buildStage, ui/app_room.cpp setHomeRoom)
extern bool gHomeRoom;
extern uint8_t gHomeLampMtl;
bool homeRoomAllowed();   // test.bat only (V2_BLOCKY_CLOUDS) and only with V2_HOME_ROOM=1 (off 2026-12-16), never the players' build

enum BindAct : int {
    kBindSprint,
    kBindJump,
    kBindCrouch,
    kBindSettings,
    kBindStack,
    kBindEditor,
    kBindRecord,
    kBindHelp,
    kBindCoords,
    kBindCraft,     // the crafting grid (user 2026-10-12) -- on X since 2026-10-25
    kBindInventory, // ...and the INVENTORY, the same showcase of what you carry, on E (user 2026-10-25)
    kBindFly,       // the dev keys from here down
    kBindConsole,
    kBindArcade,
    kBindActs
};

inline Falcor::Input::Key bindDefault(int a) {
    using K = Falcor::Input::Key;
    switch (a) {
    case kBindSprint: return K::LeftShift;
    case kBindJump: return K::Space;
    case kBindCrouch: return K::CapsLock;
    case kBindSettings: return K::Y;
    case kBindStack: return K::K;
    case kBindEditor: return K::I;
    case kBindRecord: return K::Enter;
    case kBindHelp: return K::F1;
    case kBindCoords: return K::F3;
    // (user 2026-10-25: "put the crafting key on x and the inventory menu on e") -- X tapped (held, X + the wheel is
    // still a developer's day speed: app_input)
    case kBindCraft: return K::X;
    case kBindInventory: return K::E;
    case kBindFly: return K::F;
    case kBindConsole: return K::T;
    case kBindArcade: return K::O;
    default: return K::Unknown;
    }
}

// the settings file's name for each ("bind_<name>")
inline const char *bindSaveName(int a) {
    static const char *kNames[kBindActs] = {"sprint", "jump", "crouch", "settings", "stack", "editor", "record",
                                            "help",   "coords", "craft", "inventory", "fly", "console", "arcade"};
    return a >= 0 && a < kBindActs ? kNames[a] : "";
}

// ONE LINE OF THE LIST: a fixed key, or the action whose bound key it shows
struct KeyLine {
    const char *fixedKey;   // null: the line shows bindKey(act)
    int act;                // -1: not rebindable
    const char *action;
    bool dev;               // a developer's key: listed under "dev", left out of a player build
    // ...LISTED WITH THE PLAYER'S, BUT ONLY IN A DEVELOPER'S BUILD (the dev lines themselves are not shown -- app_room
    // kDevShown): a key that works in run.bat / developer.bat and does nothing in player.bat's
    bool devBuild = false;
};

// (NOT LISTED since 2026-10-07 -- user: "remove the f3, asset editor, stack count,
// frame cap from the keybinds list", "remove right drag", then F1 (help) and ctrl+g
// (refresh) the same evening: those keys still work,
// and their actions stay bindable in code -- add a line back here to list one.
// "tab (hold) teleport" went too: the pause menu's compass opens the teleport list now.)
inline const KeyLine kKeyList[] = {
    {"left click", -1, "hit", false},   // (user 2026-10-14: "rename the left click action to hit instead of look")
    {"w a s d", -1, "walk", false},
    {nullptr, kBindSprint, "sprint", false},
    {nullptr, kBindJump, "jump", false},
    {nullptr, kBindCrouch, "crouch", false},
    {nullptr, kBindRecord, "record", false},
    // (E IS THE CRAFTING NOW -- user 2026-11-29: "update the crafting keybind to e on the ui": E hands you the crafting bench to
    //  set down (benchPlaceKey). The old X = craft line becomes "e"; the inventory's line is kept but hidden (dev: not shown),
    //  E no longer opens it -- the list keeps its length, so a live reload takes it)
    {"e", -1, "craft", false},   // (was {nullptr, kBindCraft, "craft"} -- user 2026-10-12: "add this to the players keybind list")
    {nullptr, kBindInventory, "inventory", true},   // (user 2026-10-25: "add e = inventory in the keybinds list on the esc menu")
    {"f5", -1, "view", false},   // first / third person (user 2026-10-15: "add a keybind to the keybind list for f5")
    {"esc", -1, "settings", false},   // (a toggle since 2026-10-18: open, close -- see app_input; the [Y] panel since 2026-11-19)
    {"space x2", -1, "fly", true},   // (was {nullptr, kBindFly, ...} on F -- user 2026-12-06: double space flies; app_input)
    {"shift+wheel", -1, "fly speed", true},
    // {"x + wheel", -1, "day speed", true},   // (X off everywhere -- user 2026-11-29: "remove the x keybind from everything")
    {nullptr, kBindConsole, "console", true},
    {nullptr, kBindArcade, "arcade", true},
    // the minimap (user 2026-10-25: "add the m keybind to the keybind list ... so m = map"; then, as the dev lines are not
    // shown, "add m to the keybinds menu"): with the player's keys, a developer's build only (the minimap is dev only)
    {"m", -1, "map", false, true},
    // [L] = VISUALS (user 2026-12-07: "call it visuals and put it on the keybinds list"): the water / world / shadows card
    // (drawLPanel). A developer's build only, as [L] itself is (app_input: !opt_.playerBuild)
    {"l", -1, "visuals", false, true},
};
constexpr int kKeyListCount = int(sizeof(kKeyList) / sizeof(kKeyList[0]));

// THE DRAWN BLOCK: up to kKeyRowsMax lines of kKeyRowChars characters, the key in
// the first kKeyColChars of each (Tonemap.cs.slang reads the same three numbers)
constexpr int kKeyRowsMax = 32;
constexpr int kKeyRowChars = 32;
constexpr int kKeyColChars = 15;
// THE GREY "=" BETWEEN A KEY AND ITS ACTION (user 2026-10-18: "have a grey equals sign between the text on the keybinds
// menu"): its own column, two before the action -- a key is held to the twelve before it (keyLineRow), and the tone
// map draws this column grey (Tonemap.cs.slang, kKeyCols - 2)
constexpr int kKeyEqCol = kKeyColChars - 2;

// THE CHARACTERS THE LIST CAN DRAW, in code order (code 0 is a space)
constexpr char kKeyCharset[] = " abcdefghijklmnopqrstuvwxyz0123456789+(),-.:=";

// ONE LINE OF THE TABLE, as both lists write it (the ESC menu's and the crafting grid's): the key in the first twelve
// characters, then " = " (the '=' at kKeyEqCol) and the action from kKeyColChars -- no '=' on a line with no action
// (a heading, a gap). `row` is kKeyRowChars characters.
// ...THE KEYS START `lead` IN (user 2026-10-19: "the equal sign should have equal spacing on both sides", then "a bit
// more space between the equal signs ... the press a key text doesnt fit"): TWO spaces each side of the '=' -- the
// list's longest key ends two before it (keyLead), the action starts two after (kKeyActCol) -- and a key may run on to
// the column just before the '=', so "press a key" (one longer than any key shown) fits while it waits. The colours'
// columns (Tonemap's kKeyCols: red under 15, the grey '=' at 13) are where they were.
constexpr int kKeyActCol = kKeyEqCol + 3;
inline void keyLineRow(char *row, const char *key, const char *action, int lead = 0) {
    for (int c = 0; c < kKeyRowChars; ++c) row[c] = ' ';
    for (int c = 0; key[c] && lead + c < kKeyEqCol - 1; ++c) row[lead + c] = key[c];
    if (action[0]) row[kKeyEqCol] = '=';
    for (int c = 0; action[c] && kKeyActCol + c < kKeyRowChars; ++c) row[kKeyActCol + c] = action[c];
}
// the lead for a list whose longest key is `longest` characters
inline int keyLead(int longest) { return longest >= kKeyEqCol - 2 ? 0 : kKeyEqCol - 2 - longest; }
inline uint8_t keyCharCode(char c) {
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    for (int i = 0; kKeyCharset[i]; ++i)
        if (kKeyCharset[i] == c) return uint8_t(i);
    return 0;
}

// A KEY'S NAME, as the list prints it -- twelve characters at most, and only
// characters kKeyCharset has (no / * = [ ] ; so those keys are spelled out)
inline std::string keyName(Falcor::Input::Key k) {
    using K = Falcor::Input::Key;
    const uint32_t v = uint32_t(k);
    if ((v >= 'A' && v <= 'Z') || (v >= '0' && v <= '9')) return std::string(1, char(v >= 'A' ? v - 'A' + 'a' : v));
    if (v >= uint32_t(K::F1) && v <= uint32_t(K::F12)) return "f" + std::to_string(v - uint32_t(K::F1) + 1);
    if (v >= uint32_t(K::Keypad0) && v <= uint32_t(K::Keypad9))
        return "pad " + std::to_string(v - uint32_t(K::Keypad0));
    switch (k) {
    case K::Space: return "space";
    case K::Apostrophe: return "quote";
    case K::Comma: return ",";
    case K::Minus: return "-";
    case K::Period: return ".";
    case K::Slash: return "slash";
    case K::Semicolon: return "semicolon";
    case K::Equal: return "equals";
    case K::LeftBracket: return "l bracket";
    case K::Backslash: return "backslash";
    case K::RightBracket: return "r bracket";
    case K::GraveAccent: return "grave";
    case K::Escape: return "esc";
    case K::Tab: return "tab";
    case K::Enter: return "enter";
    case K::Backspace: return "backspace";
    case K::Insert: return "insert";
    case K::Del: return "delete";
    case K::Right: return "right";
    case K::Left: return "left";
    case K::Down: return "down";
    case K::Up: return "up";
    case K::PageUp: return "page up";
    case K::PageDown: return "page down";
    case K::Home: return "home";
    case K::End: return "end";
    case K::CapsLock: return "caps lock";
    case K::ScrollLock: return "scroll lock";
    case K::NumLock: return "num lock";
    case K::PrintScreen: return "print";
    case K::Pause: return "pause";
    case K::KeypadDel: return "pad del";
    case K::KeypadDivide: return "pad divide";
    case K::KeypadMultiply: return "pad times";
    case K::KeypadSubtract: return "pad -";
    case K::KeypadAdd: return "pad +";
    case K::KeypadEnter: return "pad enter";
    case K::KeypadEqual: return "pad equals";
    case K::LeftShift: return "shift";
    case K::LeftControl: return "ctrl";
    case K::LeftAlt: return "alt";
    case K::LeftSuper: return "win";
    case K::RightShift: return "right shift";
    case K::RightControl: return "right ctrl";
    case K::RightAlt: return "right alt";
    case K::RightSuper: return "right win";
    case K::Menu: return "menu";
    default: return "?";
    }
}

// KEYS A BINDING MAY NOT TAKE: the fixed lines' own keys, and the ones the game
// uses for things the list does not show (cinema C, build B, hop G, reload R,
// water L, drop Q, screenshot 6, record F9, the clock's arrows, and \ which
// swaps the Ray Reconstruction model -- unlisted on purpose, 2026-10-08) --
// binding one of those would make one press do two things
inline bool bindReserved(Falcor::Input::Key k) {
    using K = Falcor::Input::Key;
    switch (k) {
    case K::Escape: case K::W: case K::A: case K::S: case K::D: case K::Tab:
    case K::LeftControl: case K::RightControl: case K::Backslash: case K::C: case K::B:
    case K::G: case K::R: case K::L: case K::X: case K::Q: case K::Key6: case K::F9:
    case K::Left: case K::Right: case K::Up: case K::Down: case K::F2: case K::F5: case K::F12:
    case K::M:   // the map (user 2026-10-24)
    case K::Unknown: return true;
    default: return false;
    }
}

}  // namespace v2
