/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.textures.FilterMode;
import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.client.renderer.texture.DynamicTexture;
import net.minecraft.resources.Identifier;
import org.lwjgl.system.MemoryUtil;

import java.nio.ByteBuffer;
import java.nio.IntBuffer;

/**
 * BitClient menu background (user 2026-12-03): the mango in the white room -- it drops in from the top, bounces, and spins
 * for good (MangoFrames has the clip and its intro / loop). Drawn by the title screen (TitleScreenMixin) and by every menu
 * that would show the panorama (VoxelbitScreenBackgroundMixin), all from ONE playhead: opening Options, Singleplayer or
 * Multiplayer carries on the same spin -- never a restart. The drop plays once per launch. (Replaces the title video,
 * TitleVideo, which was someone else's footage.)
 *
 * The clock moves by the time between draws, at most two frames a draw, and HOLDS rather than skips: a menu opening, or the
 * first seconds after the loading screen, stall the render thread, and a wall-clock video would jump. In a world nothing
 * draws it, so it waits; back in the menus it carries on where it was. The very first time it holds the empty room until the
 * screen runs smoothly (or {@link #HOLD_MAX_S}), so the drop is never played through the post-loading stalls.
 *
 * As the loading screen did it: the room goes on the texture once; a new frame uploads only its crop and puts the room back
 * where the last crop was.
 */
public final class MangoBackground {
    public static final int WIDTH = MangoFrames.WIDTH, HEIGHT = MangoFrames.HEIGHT;
    public static final double FPS = 30.0;

    private static final Identifier ID = MeteorClient.identifier("background/mango");

    private static DynamicTexture texture;
    private static ByteBuffer staging;
    private static boolean roomUp;
    /** The frame on screen (in MangoFrames' numbering), and where its crop is (w == 0: none). */
    private static int current;
    private static int cx, cy, cw, ch;

    private static long lastNanos;
    private static double owed;

    private static final int HOLD_SMOOTH = 12;
    private static final double SMOOTH_DT = 1.0 / 24.0, HOLD_MAX_S = 3.0;
    private static boolean rolling;
    private static int smoothRun;
    private static long firstNanos;
    private static boolean loggedDrop, loggedLoop;

    private MangoBackground() {}

    public static boolean available() {
        return MangoFrames.available();
    }

    /** Draws the current frame to cover the whole GUI area. */
    public static void draw(GuiGraphicsExtractor graphics) {
        int[] room = MangoFrames.room();
        if (texture == null) {
            if (room == null || MangoFrames.maxCropPixels() == 0) { // (still decoding the room: its white for a moment)
                MangoFrames.touch(current);
                graphics.fill(0, 0, graphics.guiWidth(), graphics.guiHeight(), 0xFFC6CCD6);
                return;
            }
            texture = new LinearTexture();
            Minecraft.getInstance().getTextureManager().register(ID, texture);
            staging = MemoryUtil.memAlloc(Math.max(MangoFrames.maxCropPixels(), 1) * 4);
        }
        MangoFrames.touch(current);

        long now = System.nanoTime();
        double dt = lastNanos == 0 ? 0 : (now - lastNanos) / 1e9;
        lastNanos = now;
        if (dt > 1.0) dt = 0; // (back from a world: carry on from the frame on screen)

        if (!roomUp) {
            if (room == null) {
                graphics.fill(0, 0, graphics.guiWidth(), graphics.guiHeight(), 0xFFC6CCD6);
                return;
            }
            MemoryUtil.memIntBuffer(texture.getPixels().getPointer(), WIDTH * HEIGHT).put(0, room);
            texture.upload();
            roomUp = true;
            cw = ch = 0;
            owed = 0;
        }

        owed = Math.min(owed + Math.min(dt * FPS, 2.0), 2.0);
        if (!rolling) {   // (the first time only: the empty room until the screen runs smoothly)
            if (firstNanos == 0) firstNanos = now;
            smoothRun = dt > 0 && dt < SMOOTH_DT ? smoothRun + 1 : 0;
            rolling = smoothRun >= HOLD_SMOOTH || (now - firstNanos) / 1e9 > HOLD_MAX_S;
            if (!rolling) owed = 0;
        }

        // Frames in play order while the clock says so; one not decoded yet holds the one on screen. The room is needed to
        // put back under the old crop -- if the decoder let it go (it was idle), wait for it.
        MangoFrames.Frame next = null;
        while (owed >= 1 && room != null) {
            MangoFrames.Frame f = MangoFrames.get(MangoFrames.next(current));
            if (f == null) {
                owed = Math.min(owed, 1);
                break;
            }
            next = f; // (two due at once: the middle one is skipped)
            current = f.index();
            owed -= 1;
        }
        if (next != null) show(room, next);
        if (rolling && !loggedDrop) {
            loggedDrop = true;
            MeteorClient.LOG.info("Menu background: the drop starts ({} ms after the first draw)", (now - firstNanos) / 1_000_000);
        }
        if (!loggedLoop && current >= MangoFrames.LOOP_START) {
            loggedLoop = true;
            MeteorClient.LOG.info("Menu background: drop + bounce played, spinning from here ({} ms after the first draw)", (now - firstNanos) / 1_000_000);
        }
        blitCover(graphics);
    }

    /** Cover-fit: fill the screen, keep 16:9, crop the overflow evenly. */
    private static void blitCover(GuiGraphicsExtractor graphics) {
        int sw = graphics.guiWidth(), sh = graphics.guiHeight();
        double scale = Math.max(sw / (double) WIDTH, sh / (double) HEIGHT);
        int w = (int) Math.ceil(WIDTH * scale), h = (int) Math.ceil(HEIGHT * scale);
        int x = (sw - w) / 2, y = (sh - h) / 2;
        graphics.blit(RenderPipelines.GUI_TEXTURED, ID, x, y, 0f, 0f, w, h, WIDTH, HEIGHT, WIDTH, HEIGHT);
    }

    private static void show(int[] room, MangoFrames.Frame f) {
        boolean covered = f.w() > 0 && f.x() <= cx && f.y() <= cy && f.x() + f.w() >= cx + cw && f.y() + f.h() >= cy + ch;
        if (cw > 0 && !covered) upload(room, WIDTH, cx, cy, cx, cy, cw, ch);
        if (f.w() > 0) upload(f.rgba(), f.w(), 0, 0, f.x(), f.y(), f.w(), f.h());
        cx = f.x();
        cy = f.y();
        cw = f.w();
        ch = f.h();
    }

    /** Uploads the {@code w x h} block of {@code src} (rows {@code stride} long) at (sx, sy) to the texture at (x, y). */
    private static void upload(int[] src, int stride, int sx, int sy, int x, int y, int w, int h) {
        IntBuffer ints = MemoryUtil.memIntBuffer(MemoryUtil.memAddress(staging), w * h);
        for (int r = 0; r < h; r++) ints.put(r * w, src, (sy + r) * stride + sx, w);
        staging.clear().limit(w * h * 4);
        RenderSystem.getDevice().createCommandEncoder().writeToTexture(texture.getTexture(), staging, 0, 0, x, y, w, h);
    }

    /** DynamicTexture with smooth (linear, clamped) sampling: the frames are scaled to the window. */
    private static final class LinearTexture extends DynamicTexture {
        LinearTexture() {
            super(() -> "BitClient menu background", WIDTH, HEIGHT, false);
            this.sampler = RenderSystem.getSamplerCache().getClampToEdge(FilterMode.LINEAR);
        }
    }
}
