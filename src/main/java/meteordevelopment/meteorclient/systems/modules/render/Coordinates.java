/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.systems.modules.render;

import meteordevelopment.meteorclient.events.render.Render2DEvent;
import meteordevelopment.meteorclient.settings.BoolSetting;
import meteordevelopment.meteorclient.settings.Setting;
import meteordevelopment.meteorclient.settings.SettingGroup;
import meteordevelopment.meteorclient.systems.hud.HudRenderer;
import meteordevelopment.meteorclient.systems.modules.Categories;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.meteorclient.utils.render.color.Color;
import meteordevelopment.orbit.EventHandler;
import net.minecraft.util.Mth;

/**
 * BitClient: voxelbit's coordinates readout (engine ui/app_gui.cpp, the showCoords_ block), top centre of the screen:
 *   - a sleek COMPASS TAPE in the modern text: 120 degrees across, a tick every 5 (taller every 15, a mark at each of
 *     the eight points), N E S W large and the four between small, N in voxelbit's red (255,64,64), the ends fading;
 *   - under it the COORDINATES "x  y  z" (the block your feet are in), light grey;
 *   - everything with voxelbit's SOFT shadow: nine faint copies round a small drop.
 * Sizes follow the screen height like voxelbit's (its U = height / 1080).
 */
public class Coordinates extends Module {
    private final SettingGroup sgGeneral = settings.getDefaultGroup();

    private final Setting<Boolean> compass = sgGeneral.add(new BoolSetting.Builder()
        .name("compass")
        .description("Shows voxelbit's compass tape above the coordinates.")
        .defaultValue(true)
        .build()
    );

    private static final String[] POINTS = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    private static final double ARC = 60; // degrees either side of the heading

    private final Color color = new Color();

    public Coordinates() {
        super(Categories.Render, "coordinates", "Shows where you are and which way you face, like voxelbit.");
    }

    @EventHandler
    private void onRender2D(Render2DEvent event) {
        if (mc.player == null || mc.gameRenderer.gameRenderState().guiRenderState.isHudHidden || mc.debugEntries.isOverlayVisible()) return;

        HudRenderer r = HudRenderer.INSTANCE;
        double fbW = mc.getWindow().getWidth(), fbH = mc.getWindow().getHeight();
        double u = fbH / 1080.0;
        double cx = fbW / 2;
        double y = 12 * u;

        r.begin(event.graphics);

        if (compass.get()) {
            double halfW = 210 * u;
            double labY = y, tickB = y + 30 * u;
            double lw = Math.max(1, Math.round(u));
            // Bearing you face: 0 = north, 90 = east (Minecraft's yaw is 0 = south).
            double heading = Mth.wrapDegrees(mc.player.getYRot() + 180);

            for (int b = 0; b < 360; b += 5) {
                double off = Mth.wrapDegrees(b - heading);
                if (Math.abs(off) > ARC) continue;
                double x = cx + off / ARC * halfW;
                double a = fade(off);

                if (b % 45 == 0) {
                    int k = b / 45;
                    boolean card = k % 2 == 0;
                    if (k == 0) color.set(255, 64, 64, (int) (255 * a));
                    else color.set(238, 240, 244, (int) (255 * (card ? 0.95 : 0.7) * a));
                    label(r, POINTS[k], x, card ? labY : labY + 5 * u, (card ? 22 : 15) * u, a);
                    color.set(238, 240, 244, (int) (255 * 0.8 * a));
                    r.quad(Math.floor(x - lw / 2), tickB - 5 * u, lw, 5 * u, color);
                } else {
                    double h = (b % 15 == 0 ? 6 : 3) * u;
                    color.set(238, 240, 244, (int) (255 * (b % 15 == 0 ? 0.6 : 0.3) * a));
                    r.quad(Math.floor(x - lw / 2), tickB - h, lw, h, color);
                }
            }
            y = tickB + 10 * u;
        }

        // The coordinates: the block your feet are in.
        String where = Mth.floor(mc.player.getX()) + "  " + Mth.floor(mc.player.getY()) + "  " + Mth.floor(mc.player.getZ());
        double scale = 18 * u / Math.max(1, r.textHeight(false, 1));
        double w = r.textWidth(where, false, scale);
        double tx = Math.floor(cx - w / 2);
        shadow(r, where, tx, y, scale, 1.8 * u, 20);
        color.set(196, 204, 214, (int) (255 * 0.95));
        r.text(where, tx, Math.floor(y), color, false, scale);

        r.end();
    }

    /** A label centred on x, its glyphs about {@code px} tall, with the soft shadow. */
    private void label(HudRenderer r, String text, double x, double top, double px, double alpha) {
        double scale = px / Math.max(1, r.textHeight(false, 1));
        double w = r.textWidth(text, false, scale);
        double lx = Math.floor(x - w / 2);
        Color c = new Color(color);
        shadow(r, text, lx, top, scale, 1.6 * px / 22, (int) (18 * alpha));
        r.text(text, lx, Math.floor(top), c, false, scale);
        color.set(c);
    }

    /** voxelbit's soft drop shadow: eight faint copies round a small drop, plus one on it. */
    private void shadow(HudRenderer r, String text, double x, double y, double scale, double radius, int alpha) {
        Color s = new Color(0, 0, 0, alpha);
        double u = radius / 1.8;
        for (int i = 0; i < 9; i++) {
            double ang = Math.PI * 2 * i / 8.0, rr = i == 8 ? 0 : radius;
            r.text(text, x + u + rr * Math.cos(ang), y + 1.4 * u + rr * Math.sin(ang), s, false, scale);
        }
    }

    /** 1 in the middle of the tape, easing to 0 at its ends. */
    private static double fade(double off) {
        double e = Mth.clamp((Math.abs(off) / ARC - 0.55) / 0.45, 0, 1);
        return 1 - e * e * (3 - 2 * e);
    }
}
