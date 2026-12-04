/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.sun.jna.Library;
import com.sun.jna.Native;
import com.sun.jna.Pointer;
import com.sun.jna.platform.win32.User32;
import com.sun.jna.platform.win32.WinDef;
import com.sun.jna.platform.win32.WinUser;
import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.Minecraft;
import org.lwjgl.sdl.SDLProperties;
import org.lwjgl.sdl.SDLVideo;

import java.io.FileReader;
import java.io.Reader;
import java.nio.file.Files;
import java.nio.file.Path;

/**
 * BitClient: the window sits EXACTLY in PowerToys FancyZones' middle zone, flush with the windows either side (user
 * 2026-12-02: "the minecraft window is slightly not centered right on the screen next to the other windows.. look to
 * powertoys for aligning it properly").
 *
 * Minecraft centres its window itself and FancyZones does not move new windows (its "move newly created windows to
 * their last known zone" is off), so the window landed a few pixels off the zone. Once the window is up, this puts its
 * VISIBLE frame (DWM's extended frame bounds -- not GetWindowRect, which counts the invisible resize borders) on the
 * zone FancyZones' layout gives: a 3-zone priority grid (25 / 50 / 25 %) with its spacing, on the monitor's work area --
 * middle zone = (work.x + W/4 + s/2, work.y + s, W/2 - s, H - 2s). On the 7680x2160 screen with s 16 that is
 * 1928,16 3824x2044, where voxelbit and the other centre windows sit. No FancyZones layout found, not Windows, or
 * fullscreen: the window is left where Minecraft put it.
 */
public final class VoxelbitWindowZone {
    private interface Dwm extends Library {
        int DwmGetWindowAttribute(WinDef.HWND hwnd, int attribute, WinDef.RECT rect, int size);
    }

    private static final int DWMWA_EXTENDED_FRAME_BOUNDS = 9;
    private static int frames;
    private static boolean done;

    private VoxelbitWindowZone() {}

    /** Every frame (GuiRendererMixin): a few frames in (the window shown and framed), place it once. */
    public static void tick() {
        if (done || VoxelbitTitleShot.ACTIVE) return;
        if (++frames < 5) return;
        done = true;
        try {
            place();
        } catch (Throwable t) {
            MeteorClient.LOG.warn("BitClient: could not place the window in its FancyZones zone", t);
        }
    }

    private static void place() {
        if (!System.getProperty("os.name", "").toLowerCase().startsWith("windows")) return;
        Minecraft mc = Minecraft.getInstance();
        if (mc.options.fullscreen().get() || mc.getWindow().isExclusiveFullscreen()) return;
        int spacing = fancyZonesSpacing();
        if (spacing < 0) return;

        long hwndPtr = SDLProperties.SDL_GetPointerProperty(SDLVideo.SDL_GetWindowProperties(mc.getWindow().handle()), SDLVideo.SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0L);
        if (hwndPtr == 0) return;
        WinDef.HWND hwnd = new WinDef.HWND(new Pointer(hwndPtr));

        WinUser.HMONITOR monitor = User32.INSTANCE.MonitorFromWindow(hwnd, WinUser.MONITOR_DEFAULTTONEAREST);
        WinUser.MONITORINFO info = new WinUser.MONITORINFO();
        if (!User32.INSTANCE.GetMonitorInfo(monitor, info).booleanValue()) return;
        WinDef.RECT work = info.rcWork;
        int w = work.right - work.left, h = work.bottom - work.top;
        int zx = work.left + w / 4 + spacing / 2, zy = work.top + spacing, zw = w / 2 - spacing, zh = h - 2 * spacing;

        // The visible frame vs the window rect: the invisible borders round it.
        WinDef.RECT outer = new WinDef.RECT(), visible = new WinDef.RECT();
        User32.INSTANCE.GetWindowRect(hwnd, outer);
        Dwm dwm = Native.load("dwmapi", Dwm.class);
        if (dwm.DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, visible, visible.size()) != 0) visible = outer;
        int dl = visible.left - outer.left, dt = visible.top - outer.top, dr = outer.right - visible.right, db = outer.bottom - visible.bottom;

        User32.INSTANCE.SetWindowPos(hwnd, null, zx - dl, zy - dt, zw + dl + dr, zh + dt + db, WinUser.SWP_NOZORDER | WinUser.SWP_NOACTIVATE);
        MeteorClient.LOG.info("BitClient: window placed in the FancyZones middle zone {},{} {}x{} (spacing {})", zx, zy, zw, zh, spacing);
    }

    /** The spacing of the applied 3-zone priority grid, or -1 if FancyZones has none. */
    private static int fancyZonesSpacing() {
        Path file = Path.of(System.getenv().getOrDefault("LOCALAPPDATA", ""), "Microsoft", "PowerToys", "FancyZones", "applied-layouts.json");
        if (!Files.isRegularFile(file)) return -1;
        try (Reader in = new FileReader(file.toFile())) {
            JsonObject root = JsonParser.parseReader(in).getAsJsonObject();
            for (JsonElement e : root.getAsJsonArray("applied-layouts")) {
                JsonObject layout = e.getAsJsonObject().getAsJsonObject("applied-layout");
                if (!"priority-grid".equals(layout.get("type").getAsString()) || layout.get("zone-count").getAsInt() != 3) continue;
                return layout.get("show-spacing").getAsBoolean() ? layout.get("spacing").getAsInt() : 0;
            }
        } catch (Exception e) {
            MeteorClient.LOG.warn("BitClient: could not read the FancyZones layout", e);
        }
        return -1;
    }
}
