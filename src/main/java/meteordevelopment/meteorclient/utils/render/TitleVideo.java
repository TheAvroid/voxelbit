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

import javax.imageio.ImageIO;
import javax.imageio.ImageReadParam;
import javax.imageio.ImageReader;
import javax.imageio.stream.ImageInputStream;
import java.awt.image.BufferedImage;
import java.awt.image.DataBufferByte;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.util.Properties;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.TimeUnit;

/**
 * BitClient title screen background: a looping video in place of the panorama, played from JPEG frames in
 * {@code <game dir>/bitclient/title-video/} (0001.jpg... + video.properties: fps, frames, width, height).
 *
 * The frames live in the INSTANCE folder, never in the jar: the current footage is someone else's YouTube video (user's
 * personal copy) and must not ship with the client. No folder -> the vanilla panorama.
 *
 * Playback as the loading video (AppleLoadingVideo): frames strictly in order, the clock capped at two frames per drawn
 * frame and holding rather than skipping. A frame here is 2304x1200 (~11 MB RGBA, ~40 ms to decode), so THREE decoder
 * threads take every third frame each, each into its own small queue; the render thread takes frame n from queue n % 3.
 * The threads stop 3 s after the title screen stops asking (memory freed) and pick up where they were when it returns.
 */
public final class TitleVideo {
    private static final int THREADS = 3, PER_THREAD = 3;
    private static final Identifier ID = MeteorClient.identifier("title/video");
    private static final File DIR = new File(MeteorClient.FOLDER, "title-video");

    private record Frame(int index, int[] rgba) {}

    private static boolean probed, present;
    private static int frames, width, height;
    private static double fps;

    @SuppressWarnings("unchecked")
    private static final ArrayBlockingQueue<Frame>[] ready = new ArrayBlockingQueue[THREADS];
    @SuppressWarnings("unchecked")
    private static final ArrayBlockingQueue<int[]>[] free = new ArrayBlockingQueue[THREADS];
    private static final Thread[] threads = new Thread[THREADS];
    /** Next frame each thread decodes (thread k: k, k+3, k+6...); survives a stop so playback resumes in place. */
    private static final int[] nextOf = new int[THREADS];
    private static volatile long lastRequest;

    private static DynamicTexture texture;
    private static Frame shown;
    private static int wantIndex;
    private static long lastNanos;
    private static double owed;

    private TitleVideo() {}

    /** True if the frames are installed (checked once). */
    public static boolean available() {
        if (!probed) {
            probed = true;
            try (InputStream in = new FileInputStream(new File(DIR, "video.properties"))) {
                Properties p = new Properties();
                p.load(in);
                fps = Double.parseDouble(p.getProperty("fps", "24"));
                frames = Integer.parseInt(p.getProperty("frames"));
                width = Integer.parseInt(p.getProperty("width"));
                height = Integer.parseInt(p.getProperty("height"));
                present = frames > 0 && width > 0 && height > 0 && new File(DIR, "0001.jpg").isFile();
            } catch (Exception e) {
                present = false;
            }
            if (present) {
                for (int k = 0; k < THREADS; k++) {
                    ready[k] = new ArrayBlockingQueue<>(PER_THREAD);
                    free[k] = new ArrayBlockingQueue<>(PER_THREAD + 2);
                    nextOf[k] = k;
                }
            }
        }
        return present;
    }

    /** Draws the current frame cover-fit over the whole GUI area (the panorama's place). */
    public static void draw(GuiGraphicsExtractor graphics) {
        if (!available()) return;
        if (texture == null) {
            texture = new LinearTexture(width, height);
            Minecraft.getInstance().getTextureManager().register(ID, texture);
        }
        lastRequest = System.currentTimeMillis();
        ensureThreads();

        long now = System.nanoTime();
        double dt = lastNanos == 0 ? 0 : (now - lastNanos) / 1e9;
        lastNanos = now;
        owed = Math.min(owed + Math.min(dt * fps, 2.0), 2.0);

        Frame next = null;
        if (shown == null) {
            next = take(wantIndex);
            owed = 0;
        } else {
            while (owed >= 1) {
                Frame f = take(wantIndex);
                if (f == null) { owed = Math.min(owed, 1); break; }
                if (next != null) recycle(next); // (two due at once: the middle one is skipped)
                next = f;
                owed -= 1;
            }
        }
        if (next != null) {
            MemoryUtil.memIntBuffer(texture.getPixels().getPointer(), width * height).put(0, next.rgba);
            texture.upload();
            recycle(shown);
            shown = next;
        }

        int sw = graphics.guiWidth(), sh = graphics.guiHeight();
        if (shown == null) {
            graphics.fill(0, 0, sw, sh, 0xFF000000); // (black for the moment before the first frame)
            return;
        }
        double scale = Math.max(sw / (double) width, sh / (double) height);
        int w = (int) Math.ceil(width * scale), h = (int) Math.ceil(height * scale);
        graphics.blit(RenderPipelines.GUI_TEXTURED, ID, (sw - w) / 2, (sh - h) / 2, 0f, 0f, w, h, width, height, width, height, ARGB.white(1f));
    }

    /** Frame {@code index} if its thread has it ready (then the wanted index moves on), else null. */
    private static Frame take(int index) {
        ArrayBlockingQueue<Frame> q = ready[index % THREADS];
        Frame f = q.peek();
        if (f == null) return null;
        // (f.index != index should not happen -- a lane's frames come in order -- but if it does, follow the lane rather
        //  than wait for a frame that is not coming)
        q.poll();
        wantIndex = (f.index + 1) % frames;
        return f;
    }

    private static void recycle(Frame f) {
        if (f != null) free[f.index % THREADS].offer(f.rgba);
    }

    private static synchronized void ensureThreads() {
        for (int k = 0; k < THREADS; k++) {
            if (threads[k] != null && threads[k].isAlive()) continue;
            int kk = k;
            threads[k] = new Thread(() -> loop(kk), "BitClient title video " + k);
            threads[k].setDaemon(true);
            threads[k].start();
        }
    }

    private static void loop(int k) {
        ImageReader reader = ImageIO.getImageReadersByFormatName("jpeg").next();
        BufferedImage scratch = new BufferedImage(width, height, BufferedImage.TYPE_3BYTE_BGR);
        ImageReadParam param = reader.getDefaultReadParam();
        param.setDestination(scratch);
        ImageIO.setUseCache(false);
        int allocated = 0;
        try {
            while (System.currentTimeMillis() - lastRequest < 3000) {
                int[] buf = free[k].poll();
                if (buf == null && allocated < PER_THREAD + 1) { buf = new int[width * height]; allocated++; }
                if (buf == null) buf = free[k].poll(50, TimeUnit.MILLISECONDS);
                if (buf == null) continue;

                int index = nextOf[k];
                File file = new File(DIR, "%04d.jpg".formatted(index + 1));
                try (ImageInputStream iis = ImageIO.createImageInputStream(file)) {
                    reader.setInput(iis, true, true);
                    reader.read(0, param);
                } catch (Exception e) {
                    MeteorClient.LOG.warn("Title video: could not decode {}", file, e);
                    free[k].offer(buf);
                    Thread.sleep(200);
                    continue;
                }
                byte[] bgr = ((DataBufferByte) scratch.getRaster().getDataBuffer()).getData();
                for (int i = 0, j = 0; i < buf.length; i++, j += 3) {
                    buf[i] = 0xFF000000 | ((bgr[j] & 0xFF) << 16) | ((bgr[j + 1] & 0xFF) << 8) | (bgr[j + 2] & 0xFF);
                }
                Frame f = new Frame(index, buf);
                while (!ready[k].offer(f, 50, TimeUnit.MILLISECONDS)) {
                    if (System.currentTimeMillis() - lastRequest >= 3000) return; // (nextOf still = this frame)
                }
                // Frame i is always lane i % THREADS: past the last frame the lane starts over at its own first (k).
                nextOf[k] = index + THREADS < frames ? index + THREADS : k;
            }
        } catch (InterruptedException ignored) {
        } finally {
            reader.dispose();
            // Let the memory go; the frames dropped are decoded again from the first of them when the screen returns.
            Frame first = ready[k].peek();
            if (first != null) nextOf[k] = first.index;
            ready[k].clear();
            free[k].clear();
        }
    }

    private static final class LinearTexture extends DynamicTexture {
        LinearTexture(int w, int h) {
            super(() -> "BitClient title video", w, h, false);
            this.sampler = RenderSystem.getSamplerCache().getClampToEdge(FilterMode.LINEAR);
        }
    }
}
