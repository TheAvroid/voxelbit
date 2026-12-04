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
import net.minecraft.util.ARGB;
import org.lwjgl.system.MemoryUtil;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.ByteBuffer;
import java.nio.IntBuffer;


/**
 * BitClient loading screen: the voxelbit MANGO take since 2026-12-02 (AppleVideoDecoder -- 300 frames at 30 fps in
 * assets/bitclient/loading/mango/, the empty room + a small crop per frame; it was the apple loop, engine/assets/loading/
 * bg_video.mp4, now kept in bitclient/footage), drawn full-screen in place of the Mojang Studios logo.
 *
 * SMOOTH, NOT ON TIME (user 2026-12-02: "the loading screen being very laggy at the start"): every frame is decoded before
 * it is due (AppleVideoDecoder starts at launch). The video's clock advances by real time but at most two frames per
 * drawn frame, and it HOLDS rather than skips -- the render thread stalls during resource loading (texture stitching,
 * shader builds), and a wall-clock video jumped ahead after each one; now it simply carries on from where it was.
 *
 * THE RENDER THREAD'S PART IS SMALL ("still hitching", 2026-12-02 9 pm): the room goes up once; after that a new frame
 * writes only its crop (and puts the room back where the last crop was) -- a sub-rectangle upload of ~5% of the picture
 * instead of copying and uploading all 3.7 MB every frame.
 */
public final class AppleLoadingVideo {
    private static final Logger LOG = LoggerFactory.getLogger("BitClient");

    public static final int FRAMES = AppleVideoDecoder.FRAMES;
    public static final int WIDTH = AppleVideoDecoder.WIDTH, HEIGHT = AppleVideoDecoder.HEIGHT;
    public static final double FPS = 30.0;

    /** Fill under the video (and what the screen fades through): the room's mid grey. */
    public static final int BACKGROUND = ARGB.color(255, 175, 182, 192);
    /** Progress bar colour: charcoal, readable on the light room. */
    public static final int BAR = ARGB.color(255, 52, 54, 60);

    private static final Identifier ID = MeteorClient.identifier("loading/apple_video");

    private static DynamicTexture texture;
    /** Staging for the sub-rectangle uploads (tightly packed rows), allocated once. */
    private static ByteBuffer staging;
    /** The room is on the texture (set once the background is up). */
    private static boolean roomUp;
    /** The frame on screen, and where its crop is (w == 0: none). */
    private static int current = AppleVideoDecoder.FIRST;
    private static int cx, cy, cw, ch;

    private static long lastNanos;
    /** Frames of video time owed (fractional), capped so a stall never turns into a jump. */
    private static double owed;
    /** HELD ON THE EMPTY ROOM UNTIL THE SCREEN RUNS SMOOTHLY (user 2026-12-02: "the loading screen is still lagging hard in
     *  the beggining"): the first seconds of a launch stall Minecraft's own render thread (its resource load), and a video
     *  played through those stalls stutters -- the drop worst of all. So the room (a moment before the mango comes in --
     *  AppleVideoDecoder.FIRST) stays up until {@link #HOLD_SMOOTH} frames in a row have come under {@link #SMOOTH_DT}
     *  apart, or {@link #HOLD_MAX_S} have passed; then it plays. */
    private static final int HOLD_SMOOTH = 20;
    private static final double SMOOTH_DT = 1.0 / 24.0, HOLD_MAX_S = 5.0;
    private static boolean rolling;
    private static int smoothRun;
    private static long firstNanos;

    /** What the log gets every few seconds while the screen is up (latest.log: "Loading video: ..."), to tell Minecraft's
     *  own stalls (slow draws) from the video's (held for a frame not yet decoded). */
    private static int statDraws, statSlow, statHeld, statShown;
    private static double statWorst;
    private static long statSince;

    private AppleLoadingVideo() {}

    /** Draws the current frame to cover the whole GUI area. {@code alpha} is the overlay's fade (0..1). */
    public static void draw(GuiGraphicsExtractor graphics, float alpha) {
        if (texture == null) {
            texture = new LinearTexture();
            Minecraft.getInstance().getTextureManager().register(ID, texture);
            staging = MemoryUtil.memAlloc(WIDTH * HEIGHT * 4);
        }
        AppleVideoDecoder.touch();

        long now = System.nanoTime();
        double dt = lastNanos == 0 ? 0 : (now - lastNanos) / 1e9;
        lastNanos = now;
        if (dt > 1.0) { // (the screen is back after a while -- a later reload: hold again, from where it was)
            rolling = false;
            smoothRun = 0;
            firstNanos = 0;
            dt = 0;
        }
        stats(now, dt);

        int[] room = AppleVideoDecoder.background();
        if (room == null) { // (decoding: at launch the room's grey for a fraction of a second; after a restart, the frame on the texture)
            if (roomUp) blitCover(graphics, alpha);
            return;
        }
        if (!roomUp) {
            MemoryUtil.memIntBuffer(texture.getPixels().getPointer(), WIDTH * HEIGHT).put(0, room);
            texture.upload();
            roomUp = true;
            cw = ch = 0;
            current = AppleVideoDecoder.FIRST; // (its frame is the room alone)
            owed = 0;
        }

        owed = Math.min(owed + Math.min(dt * FPS, 2.0), 2.0);
        if (!rolling) {   // (held on the first frame until the screen runs smoothly -- see HOLD_SMOOTH)
            if (firstNanos == 0) firstNanos = now;
            smoothRun = dt > 0 && dt < SMOOTH_DT ? smoothRun + 1 : 0;
            rolling = smoothRun >= HOLD_SMOOTH || (now - firstNanos) / 1e9 > HOLD_MAX_S;
            if (!rolling) owed = 0;
        }

        // Take frames in order while the clock says so; if the next is not decoded yet, hold the one on screen.
        AppleVideoDecoder.Frame next = null;
        while (owed >= 1) {
            AppleVideoDecoder.Frame f = AppleVideoDecoder.get((current + 1) % FRAMES);
            if (f == null) {
                owed = Math.min(owed, 1);
                statHeld++;
                break;
            }
            next = f; // (two due at once: the middle one is skipped)
            current = f.index();
            owed -= 1;
        }
        if (next != null) show(room, next);
        blitCover(graphics, alpha);
    }

    /** Cover-fit: fill the screen, keep 16:9, crop the overflow evenly. */
    private static void blitCover(GuiGraphicsExtractor graphics, float alpha) {
        int sw = graphics.guiWidth(), sh = graphics.guiHeight();
        double scale = Math.max(sw / (double) WIDTH, sh / (double) HEIGHT);
        int w = (int) Math.ceil(WIDTH * scale), h = (int) Math.ceil(HEIGHT * scale);
        int x = (sw - w) / 2, y = (sh - h) / 2;
        graphics.blit(RenderPipelines.GUI_TEXTURED, ID, x, y, 0f, 0f, w, h, WIDTH, HEIGHT, WIDTH, HEIGHT, ARGB.white(alpha));
    }

    /** Puts frame {@code f} on the texture: the room back where the last crop was (unless the new one covers it), then the
     *  new crop -- two small sub-rectangle uploads. */
    private static void show(int[] room, AppleVideoDecoder.Frame f) {
        boolean covered = f.w() > 0 && f.x() <= cx && f.y() <= cy && f.x() + f.w() >= cx + cw && f.y() + f.h() >= cy + ch;
        if (cw > 0 && !covered) upload(room, WIDTH, cx, cy, cx, cy, cw, ch);
        if (f.w() > 0) upload(f.rgba(), f.w(), 0, 0, f.x(), f.y(), f.w(), f.h());
        cx = f.x();
        cy = f.y();
        cw = f.w();
        ch = f.h();
        statShown++;
    }

    /** Uploads the {@code w x h} block of {@code src} (rows {@code stride} long) at (sx, sy) to the texture at (x, y). */
    private static void upload(int[] src, int stride, int sx, int sy, int x, int y, int w, int h) {
        IntBuffer ints = MemoryUtil.memIntBuffer(MemoryUtil.memAddress(staging), w * h);
        for (int r = 0; r < h; r++) ints.put(r * w, src, (sy + r) * stride + sx, w);
        staging.clear().limit(w * h * 4);
        RenderSystem.getDevice().createCommandEncoder().writeToTexture(texture.getTexture(), staging, 0, 0, x, y, w, h);
    }

    private static void stats(long now, double dt) {
        if (statSince == 0) statSince = now;
        if (dt > 0) {
            statDraws++;
            if (dt > 0.05) statSlow++;
            statWorst = Math.max(statWorst, dt);
        }
        if (now - statSince > 5_000_000_000L) {
            LOG.info("Loading video: {} draws in 5 s, {} over 50 ms (worst {} ms), {} frames shown, {} held for the decoder{}",
                statDraws, statSlow, (int) (statWorst * 1000), statShown, statHeld, rolling ? "" : " (still holding the room)");
            statSince = now;
            statDraws = statSlow = statHeld = statShown = 0;
            statWorst = 0;
        }
    }

    /** DynamicTexture with smooth (linear, clamped) sampling: the frames are scaled to the window. */
    private static final class LinearTexture extends DynamicTexture {
        LinearTexture() {
            super(() -> "BitClient loading video", WIDTH, HEIGHT, false);
            this.sampler = RenderSystem.getSamplerCache().getClampToEdge(FilterMode.LINEAR);
        }
    }
}
