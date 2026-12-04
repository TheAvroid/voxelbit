/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.Minecraft;

import java.lang.reflect.Method;

/**
 * BitClient: DON'T LET YOU IN UNTIL THE WORLD IS READY (user 2026-12-02: "when I first load into a singleplayer game ...
 * its very laggy, but it eventually catches up ... maybe wait to load me in so the fps stays high").
 *
 * Vanilla drops the loading-terrain screen the moment the chunk you stand in arrives; the rest of the view (Sodium
 * building every section's mesh, the shader pack compiling) then happens while you play -- the stutter. The world already
 * renders under that screen (GameRenderer draws the level whatever screen is up, and the screen does not pause the
 * server), so all it takes is to keep the screen up a little longer (VoxelbitLevelLoadingMixin), until:
 *   - Sodium reports the terrain built (SodiumWorldRenderer.isTerrainRenderComplete; vanilla's hasRenderedAllSections
 *     without Sodium), and
 *   - the last second of frames all came in under 40 ms (no hitches left),
 * with at least 1 s and at most 12 s of holding (it can never trap you on the screen).
 */
public final class VoxelbitJoinGate {
    private static final long MIN_HOLD_MS = 1000, MAX_HOLD_MS = 12000, STABLE_MS = 1000;
    private static final double HITCH_MS = 40;

    private static long readySince = -1;
    private static long lastHitch;
    private static long lastFrameNanos;
    private static boolean logged;

    private static Method sodiumInstance, sodiumComplete;
    private static boolean sodiumLooked;

    private VoxelbitJoinGate() {}

    /** Every frame (GuiRendererMixin): remembers when the last hitch was. */
    public static void frame() {
        long now = System.nanoTime();
        if (lastFrameNanos != 0 && (now - lastFrameNanos) / 1e6 > HITCH_MS) lastHitch = System.currentTimeMillis();
        lastFrameNanos = now;
    }

    /** The loading screen asks: vanilla says ready ({@code vanillaReady}) -- may it close yet? */
    public static boolean release(boolean vanillaReady) {
        long now = System.currentTimeMillis();
        if (!vanillaReady) {
            readySince = -1;
            logged = false;
            return false;
        }
        if (readySince < 0) {
            readySince = now;
            lastHitch = now; // (the frames so far count as a hitch: the clean second starts now)
        }
        long held = now - readySince;
        if (held >= MAX_HOLD_MS) return done("timeout", held);
        if (held < MIN_HOLD_MS) return false;
        if (!terrainBuilt()) return false;
        if (now - lastHitch < STABLE_MS) return false;
        return done("terrain built, frames steady", held);
    }

    private static boolean done(String why, long held) {
        if (!logged) {
            logged = true;
            MeteorClient.LOG.info("BitClient: into the world after holding the loading screen {} ms more ({})", held, why);
        }
        readySince = -1;
        return true;
    }

    private static boolean terrainBuilt() {
        if (!sodiumLooked) {
            sodiumLooked = true;
            try {
                Class<?> c = Class.forName("net.caffeinemc.mods.sodium.client.render.SodiumWorldRenderer");
                sodiumInstance = c.getMethod("instanceNullable");
                sodiumComplete = c.getMethod("isTerrainRenderComplete");
            } catch (Throwable t) {
                sodiumInstance = null;
            }
        }
        if (sodiumInstance != null) {
            try {
                Object renderer = sodiumInstance.invoke(null);
                if (renderer != null) return (Boolean) sodiumComplete.invoke(renderer);
            } catch (Throwable ignored) {
            }
        }
        Minecraft mc = Minecraft.getInstance();
        return mc.levelRenderer == null || mc.levelRenderer.hasRenderedAllSections();
    }
}
