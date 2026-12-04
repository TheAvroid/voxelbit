/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import com.mojang.blaze3d.vertex.PoseStack;
import meteordevelopment.meteorclient.MeteorClient;
import org.joml.Matrix4f;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Locale;

/**
 * BitClient: the stone pick's first-person hold IN VOXELBIT'S OWN TERMS (engine platform/app_load.cpp HeldPose): right,
 * up, forward from the eye in 10 cm voxels, yaw / pitch / roll in radians, size (1 = 10 cm voxels) -- tuned live on the
 * L panel (HandItemScreen, voxelbit's HAND ITEM card) and drawn by VoxelbitHandItemMixin through voxelbit's own
 * HeldItem::xform maths, so a pose copied from either game means the same thing in the other.
 *
 * Kept in bitclient/hand-pose.txt between launches until it is baked in (user 2026-12-02: "let me copy and paste the
 * position in here").
 */
public final class VoxelHeldPose {
    /**
     * The baked stone-pick hold: tuned by the user on the L panel and pasted in 2026-12-02 (started from voxelbit's
     * app_load.cpp HeldPose{8.512, -0.910, 8.730, 0.040, -1.420, 1.580, 1.003}).
     */
    public static final double[] VOXELBIT = {11.152, -2.368, 8.730, 0.046, -1.491, 1.530, 1.003};

    public static double x = VOXELBIT[0], y = VOXELBIT[1], z = VOXELBIT[2];
    public static double yaw = VOXELBIT[3], pitch = VOXELBIT[4], roll = VOXELBIT[5], scale = VOXELBIT[6];

    private static final File FILE = new File(MeteorClient.FOLDER, "hand-pose.txt");
    private static boolean loaded;

    private VoxelHeldPose() {}

    public static void load() {
        if (loaded) return;
        loaded = true;
        try {
            if (!FILE.isFile()) return;
            String[] p = Files.readString(FILE.toPath(), StandardCharsets.UTF_8).trim().split("\\s+");
            if (p.length < 7) return;
            x = Double.parseDouble(p[0]); y = Double.parseDouble(p[1]); z = Double.parseDouble(p[2]);
            yaw = Double.parseDouble(p[3]); pitch = Double.parseDouble(p[4]); roll = Double.parseDouble(p[5]);
            scale = Double.parseDouble(p[6]);
        } catch (Exception e) {
            MeteorClient.LOG.warn("BitClient: could not read {}", FILE, e);
        }
    }

    public static void save() {
        try {
            FILE.getParentFile().mkdirs();
            Files.writeString(FILE.toPath(), String.format(Locale.ROOT, "%.3f %.3f %.3f %.3f %.3f %.3f %.3f%n", x, y, z, yaw, pitch, roll, scale));
        } catch (Exception e) {
            MeteorClient.LOG.warn("BitClient: could not write {}", FILE, e);
        }
    }

    public static void reset() {
        x = VOXELBIT[0]; y = VOXELBIT[1]; z = VOXELBIT[2];
        yaw = VOXELBIT[3]; pitch = VOXELBIT[4]; roll = VOXELBIT[5]; scale = VOXELBIT[6];
    }

    /** voxelbit's "copy pose" line: the literal to paste into a HeldPose. */
    public static String copyText() {
        return String.format(Locale.ROOT, "stone pick  { %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff }", x, y, z, yaw, pitch, roll, scale);
    }

    /** voxelbit's axes for the pose: width, height, depth (right / up / forward). */
    private static double[][] axes() {
        double cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch), cr = Math.cos(roll), sr = Math.sin(roll);
        double[] ax = {cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp};
        double[] ay = {-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp};
        double[] az = {sy, -cy * sp, cy * cp};
        return new double[][] {ax, az, ay};
    }

    /** voxelbit's "flip x / y / z" (ui/app_gui.cpp): turn the tool over about one of its own axes. */
    public static void flip(int axis) {
        double cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch), cr = Math.cos(roll), sr = Math.sin(roll);
        double[] ax = {cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp};
        double[] ay = {-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp};
        double[] az = {sy, -cy * sp, cy * cp};
        if (axis != 0) for (int i = 0; i < 3; i++) ax[i] = -ax[i];
        if (axis != 1) for (int i = 0; i < 3; i++) ay[i] = -ay[i];
        if (axis != 2) for (int i = 0; i < 3; i++) az[i] = -az[i];
        yaw = Math.asin(Math.max(-1, Math.min(1, az[0])));
        pitch = Math.atan2(-az[1], az[2]);
        roll = Math.atan2(-ay[0], ax[0]);
    }

    /**
     * Into the first-person pose stack, AFTER Minecraft's arm transform (the hand at (0.56, -0.52, -0.72)) and before
     * the item model (whose own first-person transform is neutral): the model's middle at voxelbit's anchor, its axes
     * voxelbit's. The depth is pushed out by tan 45 / tan 35 -- voxelbit draws at 90 degrees, Minecraft's hand at 70 --
     * so it lands at the same place on screen at the same size with the voxels still 10 cm. The cubes are baked tilted
     * -45 degrees about z (for the hotbar and third person); that is undone here. Left hand: mirrored.
     */
    public static void apply(PoseStack poseStack, boolean leftHand) {
        load();
        double k = Math.tan(Math.toRadians(45)) / Math.tan(Math.toRadians(35));
        double tx = x * 0.1 - 0.56, ty = y * 0.1 + 0.52, tz = -z * 0.1 * k + 0.72;
        double[][] a = axes(); // width, height, depth -- (right, up, forward)
        // Minecraft's eye space: x right, y up, z BACK
        double[] W = {a[0][0], a[0][1], -a[0][2]}, H = {a[1][0], a[1][1], -a[1][2]}, D = {a[2][0], a[2][1], -a[2][2]};
        double det = W[0] * (H[1] * D[2] - H[2] * D[1]) - W[1] * (H[0] * D[2] - H[2] * D[0]) + W[2] * (H[0] * D[1] - H[1] * D[0]);
        if (det < 0) for (int i = 0; i < 3; i++) D[i] = -D[i];
        // R = [W H D] * Rz(+45): undo the cubes' -45 tilt
        double c = Math.cos(Math.toRadians(45)), s = Math.sin(Math.toRadians(45));
        double[] cx = new double[3], cyv = new double[3];
        for (int i = 0; i < 3; i++) {
            cx[i] = W[i] * c + H[i] * s;   // column 0 of [W H D] * Rz
            cyv[i] = -W[i] * s + H[i] * c; // column 1
        }
        if (leftHand) {
            tx = -tx;
            // mirror across x: S * M * S
            cx[1] = -cx[1]; cx[2] = -cx[2];
            cyv[0] = -cyv[0];
            D[0] = -D[0];
        }
        float sc = (float) scale;
        Matrix4f m = new Matrix4f(
            (float) cx[0] * sc, (float) cx[1] * sc, (float) cx[2] * sc, 0,
            (float) cyv[0] * sc, (float) cyv[1] * sc, (float) cyv[2] * sc, 0,
            (float) D[0] * sc, (float) D[1] * sc, (float) D[2] * sc, 0,
            0, 0, 0, 1);
        poseStack.translate((float) tx, (float) ty, (float) tz);
        poseStack.mulPose(m);
    }
}
