/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.math.Axis;

/**
 * VOXELBIT'S SWING IN FIRST PERSON (user 2026-12-03: "can you adjust the mining animation on bitclient to match
 * voxelbit"). Minecraft's is a quick 0.3 s sideways scoop that restarts halfway through every three ticks while you
 * mine; voxelbit's (engine/src/player/helditem.cpp, HeldItem::xform, and kSwingMs / kImpactMs in helditem.h) is a chop:
 * <ul>
 * <li>570 ms end to end, the blow landing at 250</li>
 * <li>WIND-UP, the first 35%: the head tips back and up (smoothstep) -- pitch -0.9 rad</li>
 * <li>STRIKE, the next 20%: slammed down and forward, accelerating (k^2) -- pitch +1.35 rad -- and dragged most of
 * the way (85%) to the middle of the screen</li>
 * <li>RECOVERY, the last 45%: smoothstep back to rest</li>
 * </ul>
 * Held, it swings over and over, each swing starting when the last has ended (never cut off halfway): Minecraft's own
 * swings are only read as "the button is down" -- see {@link #observe}.
 */
public final class VoxelbitSwing {
    private VoxelbitSwing() {}

    private static final double SWING_MS = 570.0;
    /** voxelbit's pose is in 10 cm voxels; Minecraft's hand sits ~0.72 out where voxelbit's tool sits 8.7 voxels out. */
    private static final float VOX = 0.083f;

    private static double start = -1.0e9;     // when the current voxelbit swing began (ms)
    private static double requestAt = -1.0e9; // the last time Minecraft started (or restarted) a swing (ms)
    private static float lastA;

    private static double nowMs() {
        return System.nanoTime() / 1.0e6;
    }

    /**
     * Once a frame, with Minecraft's own swing progress for the main hand (0 = none). A swing starting -- from 0, or
     * jumping back as mining restarts it -- is a request; a new voxelbit swing begins when the last is over and a
     * request is fresh (the button is still down), so a held button chains whole swings and a click is one.
     */
    public static void observe(float a) {
        double now = nowMs();
        if (a > 0 && (lastA <= 0 || a < lastA - 0.02f)) requestAt = now;
        lastA = a;
        if (now - start >= SWING_MS && requestAt > start && now - requestAt < 200) start = now;
    }

    /** 0..1 through the current swing, >= 1 at rest. */
    public static float t() {
        return (float) ((nowMs() - start) / SWING_MS);
    }

    /**
     * The swing, applied where the pose stack's origin is the hand (the grip): `handX` is how far the hand sits from
     * the middle of the screen (Minecraft's 0.56 for an item, 0.64 for the bare arm), `invert` 1 right / -1 left.
     */
    public static void apply(PoseStack ps, int invert, float handX) {
        float t = t();
        if (t >= 1.0f || t < 0.0f) return;
        float wind = 0.0f, chop = 0.0f;
        if (t < 0.35f) {
            float k = t / 0.35f;
            wind = k * k * (3.0f - 2.0f * k);
        } else if (t < 0.55f) {
            float k = (t - 0.35f) / 0.2f;
            wind = 1.0f - k;
            chop = k * k;
        } else {
            float k = (t - 0.55f) / 0.45f;
            chop = 1.0f - k * k * (3.0f - 2.0f * k);
        }
        float pitch = -0.9f * wind + 1.35f * chop;                       // radians, + = head down and forward
        float dx = invert * handX * (0.06f * wind - 0.85f * chop);       // out a little, then in to the middle
        float dy = (0.22f * wind - 0.18f * chop) * VOX;                  // up with the wind-up, down with the blow
        float dz = -(-0.05f * wind + 0.18f * chop) * VOX;                // (voxelbit's +z is forward; Minecraft's -z)
        ps.translate(dx, dy, dz);
        ps.rotateDegrees(Axis.XP, (float) Math.toDegrees(-pitch));      // (+X tips the head back toward you)
    }
}
