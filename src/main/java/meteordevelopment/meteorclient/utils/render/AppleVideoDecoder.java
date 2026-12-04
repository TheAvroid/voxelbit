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
 * BitClient loading video, the decoding half: a daemon thread decodes the mango take ONCE -- the empty room, then every
 * frame's small crop -- and keeps them all, so the render thread only ever picks up a frame that is already there.
 *
 * THE ROOM + A CROP PER FRAME (user 2026-12-02: "the loading screen for bitclient is still hitching. fix this"): the take's
 * camera never moves, so only the mango, its shadow and the dust change -- on average 5% of the picture. assets/bitclient/
 * loading/mango/ holds bg.jpg (the empty room, 1280 x 720) and, per frame, NNN.jpg = just the part that differs from it, at
 * the place frames.txt gives (x y w h, 16-pixel aligned, its edge feathered into the room; "0 0 0 0" = the room alone).
 * Before, every frame was a whole 1280 x 720 JPEG decoded while Minecraft's own loading threads had every core busy -- the
 * decoder fell behind and the screen held. Now all 300 decode in a fraction of a second at launch, about 15x less work,
 * and they stay decoded (~70 MB, only while the loading screen lives). Made by bitclient/tools/mango_crops.py.
 *
 * Pure Java -- no Minecraft classes -- so {@link meteordevelopment.meteorclient.BitClientPreLaunch} can start it the
 * moment the game launches: by the time the loading screen first draws, the frames are in.
 */
public final class AppleVideoDecoder {
    private static final Logger LOG = LoggerFactory.getLogger("BitClient");

    /** THE MANGO (user 2026-12-02: "play the mango falling animation in the bitclients loading screen"): voxelbit's mango take
     *  (source/wip/culinary/mango_take.mp4, the apple room with the mango in the apple's place, spinning on its body's middle
     *  since 9 pm) -- its frames 22..321, the steady room between the take's own white flashes, 300 frames at 30 fps.
     *  (The apple loop, the one-bite turntable and the first mango frames are kept in bitclient/footage.) */
    public static final int FRAMES = 300;
    /** Where the first play begins (user 2026-12-02: "make the apple drop in come in sooner"): frames 1-23 are the empty room
     *  (the shadow comes in at 24), so the first play starts at 23 -- the loop after it is the whole 300. 0-based. */
    public static final int FIRST = 22;
    public static final int WIDTH = 1280, HEIGHT = 720;

    private static final String DIR = "/assets/bitclient/loading/mango/";

    /** A frame: its crop's place in the picture and its pixels (RGBA as the texture holds them); w == 0 = the room alone. */
    public record Frame(int index, int x, int y, int w, int h, int[] rgba) {}

    private static volatile int[] background;
    private static final AtomicReferenceArray<Frame> frames = new AtomicReferenceArray<>(FRAMES);

    private static Thread thread;
    private static volatile long lastRequest;
    private static volatile long started;

    private AppleVideoDecoder() {}

    /** Starts (or keeps) the decoder. Safe from any thread, any number of times. */
    public static synchronized void start() {
        if (thread != null && thread.isAlive()) return;
        started = System.currentTimeMillis();
        thread = new Thread(AppleVideoDecoder::loop, "BitClient loading video");
        thread.setDaemon(true);
        thread.setPriority(Thread.MAX_PRIORITY);
        thread.start();
    }

    /** The render thread wants frames: keeps the decoder (and the decoded frames) alive until 3 s after the last call. */
    public static void touch() {
        lastRequest = System.currentTimeMillis();
        start();
    }

    /** The empty room, RGBA, WIDTH x HEIGHT -- or null if it is not decoded yet. */
    public static int[] background() {
        return background;
    }

    /** Frame {@code index} (0-based), or null if the decoder has not got to it yet. */
    public static Frame get(int index) {
        return frames.get(index);
    }

    private static boolean wanted() {
        long now = System.currentTimeMillis();
        // Before the loading screen asks (started at launch): wait up to 60 s for it. After: until 3 s without a request.
        return lastRequest == 0 ? now - started < 60_000 : now - lastRequest < 3000;
    }

    private static void loop() {
        try {
            long t0 = System.nanoTime();
            int[][] rects = readRects();
            if (rects == null) return;
            ImageIO.setUseCache(false); // (no temp files)
            ImageReader reader = ImageIO.getImageReadersByFormatName("jpeg").next();

            int[] bg = new int[WIDTH * HEIGHT];
            if (!decode(reader, DIR + "bg.jpg", WIDTH, HEIGHT, bg)) return;
            background = bg;

            // In the order they play: the first play's start, round to the frame before it.
            for (int n = 0; n < FRAMES && wanted(); n++) {
                int i = (FIRST + n) % FRAMES;
                int[] r = rects[i];
                int[] px = null;
                if (r[2] > 0) {
                    px = new int[r[2] * r[3]];
                    if (!decode(reader, DIR + "%03d.jpg".formatted(i + 1), r[2], r[3], px)) return;
                }
                frames.set(i, new Frame(i, r[0], r[1], r[2], r[3], px));
            }
            reader.dispose();
            LOG.info("Loading video: {} frames decoded in {} ms", FRAMES, (System.nanoTime() - t0) / 1_000_000);

            while (wanted()) Thread.sleep(100);
        } catch (InterruptedException ignored) {
        } catch (Exception e) {
            LOG.warn("Loading video: decoder stopped", e);
        } finally {
            // Let the memory go (a later reload decodes again).
            background = null;
            for (int i = 0; i < FRAMES; i++) frames.set(i, null);
        }
    }

    private static int[][] readRects() {
        try (InputStream in = AppleVideoDecoder.class.getResourceAsStream(DIR + "frames.txt")) {
            if (in == null) {
                LOG.warn("Loading video: no {}frames.txt", DIR);
                return null;
            }
            BufferedReader br = new BufferedReader(new InputStreamReader(in, StandardCharsets.US_ASCII));
            int[][] rects = new int[FRAMES][];
            for (int i = 0; i < FRAMES; i++) {
                String[] s = br.readLine().trim().split(" ");
                rects[i] = new int[] { Integer.parseInt(s[0]), Integer.parseInt(s[1]), Integer.parseInt(s[2]), Integer.parseInt(s[3]) };
            }
            return rects;
        } catch (Exception e) {
            LOG.warn("Loading video: could not read {}frames.txt", DIR, e);
            return null;
        }
    }

    private static boolean decode(ImageReader reader, String path, int w, int h, int[] out) {
        try (InputStream in = AppleVideoDecoder.class.getResourceAsStream(path)) {
            if (in == null) {
                LOG.warn("Loading video: missing {}", path);
                return false;
            }
            BufferedImage img;
            try (ImageInputStream iis = ImageIO.createImageInputStream(new ByteArrayInputStream(in.readAllBytes()))) {
                reader.setInput(iis, true, true);
                img = reader.read(0);
            }
            if (img.getWidth() != w || img.getHeight() != h || img.getType() != BufferedImage.TYPE_3BYTE_BGR) {
                LOG.warn("Loading video: {} is {}x{} type {}, wanted {}x{} BGR", path, img.getWidth(), img.getHeight(), img.getType(), w, h);
                return false;
            }
            // BGR bytes -> RGBA in memory (little-endian int A<<24 | B<<16 | G<<8 | R), what the texture holds.
            byte[] bgr = ((DataBufferByte) img.getRaster().getDataBuffer()).getData();
            for (int i = 0, j = 0; i < out.length; i++, j += 3) {
                out[i] = 0xFF000000 | ((bgr[j] & 0xFF) << 16) | ((bgr[j + 1] & 0xFF) << 8) | (bgr[j + 2] & 0xFF);
            }
            return true;
        } catch (Exception e) {
            LOG.warn("Loading video: could not decode {}", path, e);
            return false;
        }
    }
}
