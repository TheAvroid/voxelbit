/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.util.ARGB;

/**
 * BitClient: Mojang's loading bar, PILL SHAPED (user 2026-12-03, on the restored Mojang loading screen: "make this pill
 * shaped"). The same bar -- white outline one GUI pixel thick, a one-pixel gap, a white fill growing left to right, on
 * Mojang's red -- with fully round ends, drawn in screen pixels (not the GUI's coarse ones) so the curves are smooth:
 * one fill per pixel row, each span's ends feathered by a part-alpha pixel. The fill is its own pill; while it is
 * narrower than it is tall it is a circle of its width.
 */
public final class MojangPillBar {
    private MojangPillBar() {}

    /** Draws the bar in vanilla's box (GUI coords x0,y0 .. x1,y1), {@code progress} 0..1, {@code fade} 0..1. */
    public static void draw(GuiGraphicsExtractor graphics, int x0, int y0, int x1, int y1, float progress, float fade) {
        VoxelbitTitleShot.onLoadingFrame(progress);   // (hidden test runs only: one shot of the loading screen)
        double gs = Minecraft.getInstance().getWindow().getGuiScale();
        int alpha = Math.round(fade * 255);
        if (alpha <= 0) return;

        double L = x0 * gs, T = y0 * gs, R = x1 * gs, B = y1 * gs;
        double line = Math.max(1, Math.round(gs)), gap = line;

        graphics.pose().pushMatrix();
        graphics.pose().scale((float) (1 / gs), (float) (1 / gs));
        // outline = the outer pill less the pill one line inside it
        ring(graphics, L, T, R, B, line, alpha);
        // fill
        double fl = L + line + gap, ft = T + line + gap, fb = B - line - gap;
        double fullW = (R - line - gap) - fl;
        double w = fullW * Math.max(0, Math.min(1, progress));
        if (w > 0.5 && fb > ft) pill(graphics, fl, ft, fl + w, fb, alpha);
        graphics.pose().popMatrix();
    }

    /** Half the width of a pill's row at height {@code yc} from its middle line (radius r), 0 outside it. */
    private static double half(double r, double yc) {
        return yc * yc >= r * r ? 0 : Math.sqrt(r * r - yc * yc);
    }

    private static void pill(GuiGraphicsExtractor g, double l, double t, double r, double b, int alpha) {
        double rad = Math.min((b - t) / 2, (r - l) / 2);
        double my = (t + b) / 2;
        for (int y = (int) Math.floor(t); y < Math.ceil(b); y++) {
            double cov = Math.min(b, y + 1) - Math.max(t, y);   // (part rows at the top and bottom)
            if (cov <= 0) continue;
            double h = half(rad, y + 0.5 - my);
            if (h <= 0) continue;
            span(g, y, l + rad - h, r - rad + h, (int) Math.round(alpha * cov));
        }
    }

    private static void ring(GuiGraphicsExtractor g, double l, double t, double r, double b, double line, int alpha) {
        double rad = (b - t) / 2, inRad = rad - line;
        double my = (t + b) / 2;
        for (int y = (int) Math.floor(t); y < Math.ceil(b); y++) {
            double cov = Math.min(b, y + 1) - Math.max(t, y);
            if (cov <= 0) continue;
            double yc = y + 0.5 - my;
            double ho = half(rad, yc);
            if (ho <= 0) continue;
            int a = (int) Math.round(alpha * cov);
            double oL = l + rad - ho, oR = r - rad + ho;
            double hi = inRad > 0 ? half(inRad, yc) : 0;
            if (hi <= 0) {
                span(g, y, oL, oR, a);                          // top / bottom of the ring: the whole row
            } else {
                double iL = l + rad - hi, iR = r - rad + hi;    // (same centres: the inner pill is inset by line all round)
                span(g, y, oL, iL, a);
                span(g, y, iR, oR, a);
            }
        }
    }

    /** White from x = a to x = b on pixel row y; the end pixels get their part coverage. */
    private static void span(GuiGraphicsExtractor g, int y, double a, double b, int alpha) {
        if (b <= a || alpha <= 0) return;
        int ia = (int) Math.ceil(a), ib = (int) Math.floor(b);
        if (ib < ia) {   // (inside one pixel)
            g.fill(ib, y, ib + 1, y + 1, ARGB.color((int) Math.round(alpha * (b - a)), 255, 255, 255));
            return;
        }
        if (ib > ia) g.fill(ia, y, ib, y + 1, ARGB.color(alpha, 255, 255, 255));
        double ea = ia - a, eb = b - ib;
        if (ea > 0.004) g.fill(ia - 1, y, ia, y + 1, ARGB.color((int) Math.round(alpha * ea), 255, 255, 255));
        if (eb > 0.004) g.fill(ib, y, ib + 1, y + 1, ARGB.color((int) Math.round(alpha * eb), 255, 255, 255));
    }
}
