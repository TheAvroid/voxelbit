/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.Minecraft;
import org.lwjgl.sdl.SDLMouse;
import org.lwjgl.sdl.SDLPixels;
import org.lwjgl.sdl.SDLSurface;
import org.lwjgl.sdl.SDL_Surface;
import org.lwjgl.system.MemoryUtil;

import java.nio.ByteBuffer;

/**
 * voxelbit's menu pointer (engine platform/app_capture.cpp menuRingCursor, 11-19 "make the circle cursor even when in
 * the ui"): a smooth WHITE RING OS cursor, 4x4 supersampled coverage, hot spot in the middle. Used for every Minecraft
 * pointer (menus, inventories, the BitClient GUI).
 *   - 25% BIGGER than voxelbit's (user 2026-12-02): outer radius 15 px, 3.75 px line (was 12 / 3).
 *   - THE CLICK RING (user 2026-12-02: "when clicking, show the green circle around the cursor ... done in voxelbit"):
 *     the click ring (the mango's orange since 12-03, was voxelbit's lime hit-marker ring) 3.75 px outside it (18.75..22.5 px), fading over 250 ms -- as FRAMES cursor images
 *     (each a step of the fade), switched in by {@link #tick} every frame while it runs. The same press time drives the
 *     in-game ring round the crosshair (VoxelbitCrosshair).
 */
public final class VoxelbitCursor {
    private static final int SIZE = 48, HOT = 24, SS = 4;
    private static final float RADIUS = 15f, LINE = 3.75f, CLICK_IN = 18.75f, CLICK_OUT = 22.5f;
    /** Click-fade steps (cursor images); [0] is the plain ring. */
    private static final int FRAMES = 8;

    private static final long[] cursors = new long[FRAMES + 1];
    private static final ByteBuffer[] pixels = new ByteBuffer[FRAMES + 1]; // kept alive with their surfaces
    private static final SDL_Surface[] surfaces = new SDL_Surface[FRAMES + 1];
    private static boolean failed, appliedOnce, wasDown, wasRight;
    private static long clickNanos = -1;
    private static int shownFrame = -1;

    private VoxelbitCursor() {}

    /** The plain ring cursor (made on first use), or 0 if SDL could not make it. Main thread only. */
    public static long get() {
        return frame(0);
    }

    /** The cursor to show now: the plain ring, or a step of the click fade. */
    public static long current() {
        long c = frame(fadeStep());
        return c != 0 ? c : get();
    }

    /**
     * How far into the ring's fade we are, in ms: 0 (full) all the while the LEFT button is held (user 2026-12-02: "have
     * the green circle stick around as long as Im pressing the left click down"), then the time since it was let go;
     * a right click is a flash from its press. -1 before the first click.
     */
    public static double clickAgeMs() {
        if (wasDown) return 0;
        return clickNanos < 0 ? -1 : (System.nanoTime() - clickNanos) / 1e6;
    }

    private static int fadeStep() {
        double age = clickAgeMs();
        if (age < 0 || age >= VoxelbitCrosshair.CLICK_MS) return 0;
        return 1 + Math.min(FRAMES - 1, (int) (age / VoxelbitCrosshair.CLICK_MS * FRAMES));
    }

    /** Every frame (GuiRendererMixin): notices a press (left or right, in menus or in game), runs the pointer's fade. */
    public static void tick() {
        Minecraft mc = Minecraft.getInstance();
        // The buttons straight from SDL: MouseHandler.isLeftPressed only follows presses while NO screen is open, so in
        // menus it never saw a click (user 2026-12-02: "clicking doesnt show the green circle around the cursor").
        int buttons = SDLMouse.nSDL_GetMouseState(0L, 0L);
        boolean left = (buttons & SDLMouse.SDL_BUTTON_LMASK) != 0, right = (buttons & SDLMouse.SDL_BUTTON_RMASK) != 0;
        if (wasDown && !left) clickNanos = System.nanoTime();          // left let go: the fade starts now
        if (right && !wasRight) clickNanos = System.nanoTime();        // right pressed: a flash
        wasDown = left;                                                // (wasDown = the left button held)
        wasRight = right;

        if (mc.mouseHandler.isMouseGrabbed() || failed) { shownFrame = -1; return; } // (in game the crosshair has the ring)
        int k = fadeStep();
        if (k != shownFrame) {
            long c = frame(k);
            if (c != 0) SDLMouse.SDL_SetCursor(c);
            shownFrame = k;
        }
    }

    private static long frame(int k) {
        if (failed) return 0;
        if (cursors[k] != 0) return cursors[k];

        // Fade step k (1..FRAMES): the orange ring at alpha 1 - (k-1)/FRAMES; step 0 = none.
        float lime = k == 0 ? 0 : 1f - (k - 1f) / FRAMES;
        ByteBuffer px = MemoryUtil.memAlloc(SIZE * SIZE * 4);
        for (int y = 0; y < SIZE; y++) {
            for (int x = 0; x < SIZE; x++) {
                int ring = 0, outer = 0;
                for (int sy = 0; sy < SS; sy++) {
                    for (int sx = 0; sx < SS; sx++) {
                        float dx = x + (sx + 0.5f) / SS - HOT, dy = y + (sy + 0.5f) / SS - HOT;
                        float d = (float) Math.sqrt(dx * dx + dy * dy);
                        if (d <= RADIUS && d >= RADIUS - LINE) ring++;
                        else if (d >= CLICK_IN && d <= CLICK_OUT) outer++;
                    }
                }
                float aw = ring / (float) (SS * SS), ag = outer / (float) (SS * SS) * lime;
                int i = (y * SIZE + x) * 4;
                if (aw >= ag) {
                    px.put(i, (byte) 255).put(i + 1, (byte) 255).put(i + 2, (byte) 255).put(i + 3, (byte) Math.round(aw * 255));
                } else { // RGBA, straight alpha
                    px.put(i, (byte) VoxelbitCrosshair.RING_R).put(i + 1, (byte) VoxelbitCrosshair.RING_G).put(i + 2, (byte) VoxelbitCrosshair.RING_B)
                        .put(i + 3, (byte) Math.round(ag * 255));
                }
            }
        }
        pixels[k] = px;
        surfaces[k] = SDLSurface.SDL_CreateSurfaceFrom(SIZE, SIZE, SDLPixels.SDL_PIXELFORMAT_RGBA32, px, SIZE * 4);
        if (surfaces[k] != null) cursors[k] = SDLMouse.SDL_CreateColorCursor(surfaces[k], HOT, HOT);
        if (cursors[k] == 0 && k == 0) {
            failed = true;
            MeteorClient.LOG.warn("BitClient: could not create the ring cursor; keeping the system pointer");
        }
        return cursors[k];
    }

    /** Puts the ring up now (the first pointer Minecraft shows never goes through CursorType.select). */
    public static void applyOnce() {
        if (appliedOnce) return;
        appliedOnce = true;
        long c = get();
        if (c != 0) SDLMouse.SDL_SetCursor(c);
    }
}
