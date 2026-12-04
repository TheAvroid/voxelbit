/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import javax.imageio.ImageIO;
import javax.imageio.ImageReader;
import javax.imageio.stream.ImageInputStream;
import java.awt.image.BufferedImage;
import java.awt.image.DataBufferByte;
import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicReferenceArray;

/**
 * BitClient menu background, the decoding half (MangoBackground draws). THE MANGO IN THE WHITE ROOM (user 2026-12-03:
 * "replace the background with the mango spinning in the white scene. have the mango drop from the top and the bounce
 * animation where it then spins. after that, just keep it spinning. if the user goes to another menu, keep the mango
 * spinning").
 *
 * The frames: voxelbit's mango take (source/wip/culinary/mango_take.mp4, 2048 x 1152, 30 fps), its frames 36..270 made by
 * bitclient/tools/mango_crops.py into assets/bitclient/background/mango/: bg.jpg = the empty room, NNN.jpg = per frame just
 * the part that differs from it, at frames.txt's x y w h ("0 0 0 0" = the room alone). In this clip's numbering:
 *   0..115   INTRO, played once per launch -- a moment of empty room, the shadow, the mango falling in from the top,
 *            a big bounce, a small one, the spin coming up to speed (take frames 36..151);
 *   116..234 LOOP, one full turn at steady speed (take 152..270, 119 frames, ~4 s), repeated for good -- 270 runs into 152
 *            seamlessly (measured: the seam differs from a normal frame step by about a tenth).
 *
 * All 235 decoded would be ~110 MB, so they are not: the JPEGs (2.4 MB) stay in memory and this daemon thread keeps only
 * the next {@link #AHEAD} frames after the playhead decoded (a crop is ~2 ms), dropping the ones behind. It stops, and lets
 * everything but the JPEGs go, {@link #IDLE_MS} after the last draw (in a world); the next draw starts it again.
 *
 * Pure Java -- no Minecraft classes -- so BitClientPreLaunch can start it at launch: the room and the first frames are ready
 * when the title screen first draws.
 */
public final class MangoFrames {
    private static final Logger LOG = LoggerFactory.getLogger("BitClient");

    public static final int WIDTH = 2048, HEIGHT = 1152;
    public static final int FRAMES = 235;
    public static final int LOOP_START = 116;
    private static final int AHEAD = 24;
    private static final long IDLE_MS = 10_000;

    private static final String DIR = "/assets/bitclient/background/mango/";

    /** A frame: its crop's place in the picture and its pixels (RGBA as the texture holds them); w == 0 = the room alone. */
    public record Frame(int index, int x, int y, int w, int h, int[] rgba) {}

    private static volatile boolean missing, checked;
    private static volatile int[][] rects;
    private static volatile byte[][] jpegs;
    private static volatile int[] room;
    private static volatile int maxCropPixels;
    private static final AtomicReferenceArray<Frame> decoded = new AtomicReferenceArray<>(FRAMES);

    private static Thread thread;
    private static volatile long lastRequest;
    /** The frame on screen (MangoBackground sets it): the decoder works ahead of it. */
    private static volatile int playhead = 0;

    private MangoFrames() {}

    /** The frame after {@code i} in play order: the intro once, then the turn for good. */
    public static int next(int i) {
        return i + 1 < FRAMES ? i + 1 : LOOP_START;
    }

    /** At launch (BitClientPreLaunch): starts the decoder and gives Mojang's loading screen a minute before it may idle. */
    public static void startAtLaunch() {
        lastRequest = System.currentTimeMillis() + 60_000;
        start();
    }

    /** Starts (or keeps) the decoder. Safe from any thread, any number of times. */
    public static synchronized void start() {
        if (missing) return;
        lastRequest = Math.max(lastRequest, System.currentTimeMillis());
        if (thread != null && thread.isAlive()) return;
        thread = new Thread(MangoFrames::loop, "BitClient menu background");
        thread.setDaemon(true);
        thread.start();
    }

    /** The render thread is drawing frame {@code index}: keeps the decoder going, working ahead of it. */
    public static void touch(int index) {
        playhead = index;
        lastRequest = Math.max(lastRequest, System.currentTimeMillis());
        if (thread == null || !thread.isAlive()) start();
    }

    /** False when the frames are not in the jar (the menus then keep the vanilla panorama). */
    public static boolean available() {
        if (!checked) {
            try (InputStream in = MangoFrames.class.getResourceAsStream(DIR + "frames.txt")) {
                if (in == null) missing = true;
            } catch (Exception e) {
                missing = true;
            }
            checked = true;
        }
        return !missing;
    }

    /** The empty room, RGBA, WIDTH x HEIGHT -- or null if it is not decoded yet. */
    public static int[] room() {
        return room;
    }

    /** The biggest crop, in pixels (0 until the frame list is read). */
    public static int maxCropPixels() {
        return maxCropPixels;
    }

    /** Frame {@code index}, or null if it is not decoded yet. */
    public static Frame get(int index) {
        return decoded.get(index);
    }

    private static void loop() {
        try {
            long t0 = System.nanoTime();
            if (jpegs == null && !load()) return;
            ImageIO.setUseCache(false); // (no temp files)
            ImageReader reader = ImageIO.getImageReadersByFormatName("jpeg").next();

            if (room == null) {
                int[] bg = new int[WIDTH * HEIGHT];
                if (!decode(reader, readResource(DIR + "bg.jpg"), WIDTH, HEIGHT, bg, "bg.jpg")) return;
                room = bg;
                LOG.info("Menu background: room + frame list ready in {} ms", (System.nanoTime() - t0) / 1_000_000);
            }

            while (System.currentTimeMillis() - lastRequest < IDLE_MS) {
                int head = playhead;
                boolean[] keep = new boolean[FRAMES];
                // the one on screen, then AHEAD after it in play order: decode what is missing, nearest first
                int i = head;
                boolean worked = false;
                for (int n = 0; n <= AHEAD; n++, i = next(i)) {
                    keep[i] = true;
                    if (decoded.get(i) == null && !worked) {
                        decoded.set(i, decodeFrame(reader, i));
                        worked = true;   // (one per pass, so a jump of the playhead is seen at once)
                    }
                }
                for (int k = 0; k < FRAMES; k++) if (!keep[k] && decoded.get(k) != null) decoded.set(k, null);
                if (!worked) Thread.sleep(4);
            }
            reader.dispose();
        } catch (InterruptedException ignored) {
        } catch (Exception e) {
            LOG.warn("Menu background: decoder stopped", e);
        } finally {
            // Idle (in a world): let the decoded frames and the room go -- the JPEGs stay, the next draw decodes again.
            room = null;
            for (int k = 0; k < FRAMES; k++) decoded.set(k, null);
        }
    }

    private static Frame decodeFrame(ImageReader reader, int i) {
        int[] r = rects[i];
        if (r[2] == 0) return new Frame(i, 0, 0, 0, 0, null);
        int[] px = new int[r[2] * r[3]];
        if (!decode(reader, jpegs[i], r[2], r[3], px, "%03d.jpg".formatted(i + 1))) return new Frame(i, 0, 0, 0, 0, null);
        return new Frame(i, r[0], r[1], r[2], r[3], px);
    }

    /** Reads frames.txt and every crop's JPEG bytes into memory (once). */
    private static boolean load() {
        try (InputStream in = MangoFrames.class.getResourceAsStream(DIR + "frames.txt")) {
            if (in == null) {
                missing = true;
                LOG.warn("Menu background: no {}frames.txt", DIR);
                return false;
            }
            BufferedReader br = new BufferedReader(new InputStreamReader(in, StandardCharsets.US_ASCII));
            int[][] rs = new int[FRAMES][];
            byte[][] js = new byte[FRAMES][];
            int max = 0;
            for (int i = 0; i < FRAMES; i++) {
                String[] s = br.readLine().trim().split(" ");
                rs[i] = new int[] { Integer.parseInt(s[0]), Integer.parseInt(s[1]), Integer.parseInt(s[2]), Integer.parseInt(s[3]) };
                max = Math.max(max, rs[i][2] * rs[i][3]);
                if (rs[i][2] > 0) js[i] = readResource(DIR + "%03d.jpg".formatted(i + 1));
            }
            rects = rs;
            jpegs = js;
            maxCropPixels = max;
            return true;
        } catch (Exception e) {
            missing = true;
            LOG.warn("Menu background: could not read the frames", e);
            return false;
        }
    }

    private static byte[] readResource(String path) throws java.io.IOException {
        try (InputStream in = MangoFrames.class.getResourceAsStream(path)) {
            if (in == null) throw new java.io.FileNotFoundException(path);
            return in.readAllBytes();
        }
    }

    private static boolean decode(ImageReader reader, byte[] jpeg, int w, int h, int[] out, String name) {
        try {
            BufferedImage img;
            try (ImageInputStream iis = ImageIO.createImageInputStream(new ByteArrayInputStream(jpeg))) {
                reader.setInput(iis, true, true);
                img = reader.read(0);
            }
            if (img.getWidth() != w || img.getHeight() != h || img.getType() != BufferedImage.TYPE_3BYTE_BGR) {
                LOG.warn("Menu background: {} is {}x{} type {}, wanted {}x{} BGR", name, img.getWidth(), img.getHeight(), img.getType(), w, h);
                return false;
            }
            // BGR bytes -> RGBA in memory (little-endian int A<<24 | B<<16 | G<<8 | R), what the texture holds.
            byte[] bgr = ((DataBufferByte) img.getRaster().getDataBuffer()).getData();
            for (int i = 0, j = 0; i < out.length; i++, j += 3) {
                out[i] = 0xFF000000 | ((bgr[j] & 0xFF) << 16) | ((bgr[j + 1] & 0xFF) << 8) | (bgr[j + 2] & 0xFF);
            }
            return true;
        } catch (Exception e) {
            LOG.warn("Menu background: could not decode {}", name, e);
            return false;
        }
    }
}
