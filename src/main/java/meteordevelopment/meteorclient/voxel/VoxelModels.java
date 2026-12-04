/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.blaze3d.vertex.VertexConsumer;
import meteordevelopment.meteorclient.MeteorClient;

import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * BitClient: voxelbit's animated voxel animals (game/assets/life/<species>/<clip>/NN.vox + clips.json -- copied into
 * assets/bitclient/voxel/), turned into meshes once and drawn by the deer and chicken renderers.
 *
 * Each frame keeps only the voxel faces with air beside them (one quad each, the voxel's palette colour). Model space
 * is Minecraft's: the voxel model's z is up (feet at 0), its y runs head (low) to tail and becomes -Z..+Z (the head at
 * -Z, as vanilla models face before their 180 degree turn), its x is mirrored to keep the handedness. One centre per
 * species (from idle frame 0) so every clip stands in the same place.
 */
public final class VoxelModels {
    public static final String[] CLIPS = {"walk", "run", "idle", "graze", "drink", "alert"};
    public static final int WALK = 0, RUN = 1, IDLE = 2, GRAZE = 3, DRINK = 4, ALERT = 5;

    /** One frame's faces: per quad the voxel (x, y, z), the face (0..5: +x -x +y -y +z -z) and the colour (ARGB). */
    public static final class Frame {
        final short[] voxel;
        final byte[] face;
        final int[] color;
        final int quads;

        Frame(short[] voxel, byte[] face, int[] color, int quads) {
            this.voxel = voxel;
            this.face = face;
            this.color = color;
            this.quads = quads;
        }
    }

    public static final class Clip {
        public final Frame[] frames;
        public final double fps;
        public final int loopFrom;

        Clip(Frame[] frames, double fps, int loopFrom) {
            this.frames = frames;
            this.fps = fps;
            this.loopFrom = loopFrom;
        }

        /** The frame {@code seconds} into the clip (looping, from loopFrom on). */
        public Frame at(double seconds) {
            int n = frames.length;
            int f = (int) Math.floor(seconds * fps);
            if (f < 0) f = 0;
            if (f >= n) f = loopFrom + (f - loopFrom) % Math.max(1, n - loopFrom);
            return frames[Math.min(n - 1, f)];
        }
    }

    public static final class Species {
        public final Clip[] clips = new Clip[CLIPS.length];
        float cx, cy, z0;
    }

    private static final Map<String, Species> LOADED = new ConcurrentHashMap<>();
    private static final Map<String, Boolean> LOADING = new ConcurrentHashMap<>();

    private VoxelModels() {}

    /** The species' meshes, or null while they are still being built (a background thread, started on first ask). */
    public static Species get(String species) {
        Species s = LOADED.get(species);
        if (s != null) return s;
        if (LOADING.putIfAbsent(species, Boolean.TRUE) == null) {
            Thread t = new Thread(() -> {
                try {
                    LOADED.put(species, load(species));
                } catch (Exception e) {
                    MeteorClient.LOG.error("BitClient: could not build the voxel {}", species, e);
                }
            }, "BitClient voxel " + species);
            t.setDaemon(true);
            t.start();
        }
        return null;
    }

    /** Starts building every species now (client start), so the first animal seen is ready. */
    public static void preload(String... species) {
        for (String s : species) get(s);
    }

    private static Species load(String species) throws Exception {
        String base = "/assets/bitclient/voxel/" + species + "/";
        JsonObject clipsJson;
        try (InputStream in = VoxelModels.class.getResourceAsStream(base + "clips.json")) {
            clipsJson = JsonParser.parseReader(new InputStreamReader(in, StandardCharsets.UTF_8)).getAsJsonObject();
        }
        Species s = new Species();

        // The centre: idle frame 0's footprint (x, y middle) and its lowest voxel (the feet).
        Vox idle0 = readVox(base + (clipsJson.has("idle") ? "idle" : "swim") + "/00.vox");
        int minX = Integer.MAX_VALUE, maxX = Integer.MIN_VALUE, minY = Integer.MAX_VALUE, maxY = Integer.MIN_VALUE, minZ = Integer.MAX_VALUE;
        for (int i = 0; i < idle0.count; i++) {
            minX = Math.min(minX, idle0.x[i]); maxX = Math.max(maxX, idle0.x[i]);
            minY = Math.min(minY, idle0.y[i]); maxY = Math.max(maxY, idle0.y[i]);
            minZ = Math.min(minZ, idle0.z[i]);
        }
        s.cx = (minX + maxX + 1) / 2f;
        s.cy = (minY + maxY + 1) / 2f;
        s.z0 = minZ;

        // The species' own clips; the ones it has not got borrow from those it has (a fish has only idle + swim: walking
        // and running are its swim, the rest its idle).
        Map<String, Clip> own = new HashMap<>();
        for (String name : clipsJson.keySet()) {
            JsonObject spec = clipsJson.get(name).isJsonObject() ? clipsJson.getAsJsonObject(name) : null;
            if (spec == null || !spec.has("frames")) continue;
            int n = spec.get("frames").getAsInt();
            Frame[] frames = new Frame[n];
            for (int f = 0; f < n; f++) frames[f] = mesh(readVox(base + name + "/%02d.vox".formatted(f)));
            own.put(name, new Clip(frames, spec.get("fps").getAsDouble(), spec.has("loopFrom") ? spec.get("loopFrom").getAsInt() : 0));
        }
        Clip moving = own.getOrDefault("walk", own.getOrDefault("swim", own.get("idle")));
        Clip still = own.getOrDefault("idle", moving);
        for (int c = 0; c < CLIPS.length; c++) {
            Clip clip = own.get(CLIPS[c]);
            if (clip == null) clip = (c == WALK || c == RUN) ? (c == RUN ? own.getOrDefault("swim", moving) : moving) : still;
            s.clips[c] = clip;
        }
        int quads = 0, frames = 0;
        for (Clip c : own.values()) for (Frame f : c.frames) { quads += f.quads; frames++; }
        MeteorClient.LOG.info("BitClient: voxel {} built -- {} frames, {} quads", species, frames, quads);
        return s;
    }

    // ---- .vox (MagicaVoxel): SIZE / XYZI / RGBA

    private record Vox(int count, int[] x, int[] y, int[] z, int[] argb) {}

    private static Vox readVox(String path) throws Exception {
        byte[] b;
        try (InputStream in = VoxelModels.class.getResourceAsStream(path)) {
            if (in == null) throw new IllegalStateException("missing " + path);
            b = in.readAllBytes();
        }
        ByteBuffer buf = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);
        int[] palette = null;
        int[] xs = null, ys = null, zs = null, ci = null;
        int count = 0;
        int i = 8;
        // MAIN, then its children
        int mainContent = buf.getInt(i + 4);
        i += 12 + mainContent;
        while (i + 12 <= b.length) {
            String id = new String(b, i, 4, StandardCharsets.US_ASCII);
            int n = buf.getInt(i + 4), m = buf.getInt(i + 8);
            int o = i + 12;
            if (id.equals("XYZI") && xs == null) {
                count = buf.getInt(o);
                xs = new int[count]; ys = new int[count]; zs = new int[count]; ci = new int[count];
                for (int k = 0; k < count; k++) {
                    xs[k] = b[o + 4 + 4 * k] & 0xFF;
                    ys[k] = b[o + 5 + 4 * k] & 0xFF;
                    zs[k] = b[o + 6 + 4 * k] & 0xFF;
                    ci[k] = b[o + 7 + 4 * k] & 0xFF;
                }
            } else if (id.equals("RGBA")) {
                palette = new int[256];
                for (int k = 0; k < 256; k++) {
                    int r = b[o + 4 * k] & 0xFF, g = b[o + 4 * k + 1] & 0xFF, bl = b[o + 4 * k + 2] & 0xFF;
                    palette[k] = 0xFF000000 | (r << 16) | (g << 8) | bl;
                }
            }
            i = o + n + m;
        }
        if (xs == null) throw new IllegalStateException("no voxels in " + path);
        int[] argb = new int[count];
        for (int k = 0; k < count; k++) argb[k] = palette != null ? palette[(ci[k] - 1) & 0xFF] : 0xFFFFFFFF;
        return new Vox(count, xs, ys, zs, argb);
    }

    private static final int[][] DIRS = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

    private static Frame mesh(Vox v) {
        Map<Integer, Integer> occ = new HashMap<>(v.count * 2);
        for (int k = 0; k < v.count; k++) occ.put(key(v.x[k], v.y[k], v.z[k]), k);
        int max = v.count * 6;
        short[] vox = new short[max * 3];
        byte[] face = new byte[max];
        int[] col = new int[max];
        int q = 0;
        for (int k = 0; k < v.count; k++) {
            for (int d = 0; d < 6; d++) {
                if (occ.containsKey(key(v.x[k] + DIRS[d][0], v.y[k] + DIRS[d][1], v.z[k] + DIRS[d][2]))) continue;
                vox[q * 3] = (short) v.x[k];
                vox[q * 3 + 1] = (short) v.y[k];
                vox[q * 3 + 2] = (short) v.z[k];
                face[q] = (byte) d;
                col[q] = v.argb[k];
                q++;
            }
        }
        return new Frame(java.util.Arrays.copyOf(vox, q * 3), java.util.Arrays.copyOf(face, q), java.util.Arrays.copyOf(col, q), q);
    }

    private static int key(int x, int y, int z) {
        return ((x + 8) & 0x3FF) | (((y + 8) & 0x3FF) << 10) | (((z + 8) & 0x3FF) << 20);
    }

    // ---- drawing

    /** The four corners of each face (voxel-space offsets), as a loop. */
    private static final float[][][] CORNERS = {
        {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}}, // +x
        {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}, // -x
        {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}}, // +y
        {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, // -y
        {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}}, // +z
        {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}}, // -z
    };
    /** Each face's normal in Minecraft model space (x mirrored; voxel y -> Z, voxel z -> Y). */
    private static final float[][] NORMALS = {{-1, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}};

    /** Writes a frame's quads at {@code scale} blocks per voxel (the pose already placed and turned). */
    public static void emit(Species s, Frame f, float scale, PoseStack.Pose pose, VertexConsumer buf, int light, int overlay) {
        for (int q = 0; q < f.quads; q++) {
            int x = f.voxel[q * 3], y = f.voxel[q * 3 + 1], z = f.voxel[q * 3 + 2];
            int d = f.face[q];
            int c = f.color[q];
            float[] n = NORMALS[d];
            for (float[] k : CORNERS[d]) {
                float mx = -((x + k[0]) - s.cx) * scale;
                float my = ((z + k[2]) - s.z0) * scale;
                float mz = ((y + k[1]) - s.cy) * scale;
                buf.addVertex(pose, mx, my, mz).setColor(c).setUv(0.5f, 0.5f).setOverlay(overlay).setLight(light).setNormal(pose, n[0], n[1], n[2]);
            }
        }
    }
}
