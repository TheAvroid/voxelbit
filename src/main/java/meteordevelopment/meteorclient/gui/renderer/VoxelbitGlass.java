/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.renderer;

import meteordevelopment.meteorclient.renderer.MeshBuilder;
import meteordevelopment.meteorclient.utils.render.color.Color;

/**
 * BitClient: voxelbit's UI shapes (engine ui/app_gui.cpp drawYPanel -- yGlassBody, the shadow rings, yLed), drawn into
 * the GUI's colour mesh with a colour per vertex:
 *   - ROUNDED glass: one fill whose alpha is 45% at the top easing (smoothstep) to full -- "transparency, not a sheen";
 *   - SOFT SHADOW: rings OUTSIDE the outline only, fading out (a filled shadow under translucent glass shows its corners);
 *   - LED: a comet of light running round the edge (head every 3 s, 40% tail, rest dark) in voxelbit's four vivid
 *     colours, which flow round at 0.25 rev/s.
 * All sizes are in the GUI's own pixels.
 */
public final class VoxelbitGlass {
    private static final int CORNER_SEGMENTS = 8;
    /** voxelbit's LED stops (the brighter set, 11-19): blue, violet, pink, amber. */
    private static final int[][] LED = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}};

    private static final Color tmp = new Color();
    private static double[] px = new double[256], py = new double[256];

    private VoxelbitGlass() {}

    // ---------------------------------------------------------------------------------------------------------------
    // Where the shapes go: Meteor's GUI mesh, or (VoxelbitUi) a mesh in Minecraft's own GUI pass.

    /** A colour mesh the shapes write into: vertices (position + colour) and quads of 4 of them, wound TL, BL, BR, TR. */
    public interface Sink {
        int vert(double x, double y, Color c);

        void quad(int a, int b, int c, int d);

        default void reserve(int vertices, int indices) {}
    }

    /** Meteor's GUI renderer as a sink. */
    public static Sink sink(GuiRenderer renderer) {
        MeshBuilder m = renderer.colorMesh();
        return new Sink() {
            @Override
            public int vert(double x, double y, Color c) {
                return m.vec2(x, y).color(c).next();
            }

            @Override
            public void quad(int a, int b, int c, int d) {
                m.quad(a, b, c, d);
            }

            @Override
            public void reserve(int vertices, int indices) {
                m.ensureCapacity(vertices, indices);
            }
        };
    }

    public static void glass(GuiRenderer r, double x, double y, double w, double h, double rad, Color body, double topAlpha, double clearH) {
        glass(sink(r), x, y, w, h, rad, body, topAlpha, clearH);
    }

    public static void gradient(GuiRenderer r, double x, double y, double w, double h, double rad, Color top, Color bottom) {
        gradient(sink(r), x, y, w, h, rad, top, bottom);
    }

    public static void ledFill(GuiRenderer r, double x, double y, double w, double h, double rad, double alpha, double span, double phase) {
        ledFill(sink(r), x, y, w, h, rad, alpha, span, phase);
    }

    public static void shadow(GuiRenderer r, double x, double y, double w, double h, double rad, int rings, double step, int maxAlpha) {
        shadow(sink(r), x, y, w, h, rad, rings, step, maxAlpha);
    }

    public static void led(GuiRenderer r, double x, double y, double w, double h, double rad, double width, double periodS, double phase) {
        led(sink(r), x, y, w, h, rad, width, periodS, phase, 1.0); // (Meteor draws in px)
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Glass body

    /** A rounded rectangle filled with {@code body}; its alpha is {@code topAlpha} x at the top, full by {@code clearH}. */
    public static void glass(Sink renderer, double x, double y, double w, double h, double r, Color body, double topAlpha, double clearH) {
        if (w <= 0 || h <= 0) return;
        r = Math.max(0, Math.min(r, Math.min(w, h) / 2));
        Sink m = renderer;

        // Row heights: down the top corner, through the fade, down the bottom corner.
        double[] ys = new double[CORNER_SEGMENTS * 2 + 12];
        int n = 0;
        for (int i = 0; i <= CORNER_SEGMENTS; i++) ys[n++] = r * (1 - Math.cos(Math.PI / 2 * i / CORNER_SEGMENTS));
        for (int i = 1; i <= 8; i++) ys[n++] = clearH * i / 8.0;
        for (int i = 0; i <= CORNER_SEGMENTS; i++) ys[n++] = h - r * (1 - Math.cos(Math.PI / 2 * i / CORNER_SEGMENTS));
        java.util.Arrays.sort(ys, 0, n);

        int prevL = -1, prevR = -1;
        double last = -1;
        m.reserve(n * 2, n * 6);
        for (int i = 0; i < n; i++) {
            double dy = Math.max(0, Math.min(h, ys[i]));
            if (prevL >= 0 && dy - last < 0.01) continue;

            double inset = 0;
            if (dy < r) inset = r - Math.sqrt(Math.max(0, r * r - (r - dy) * (r - dy)));
            else if (dy > h - r) inset = r - Math.sqrt(Math.max(0, r * r - (dy - (h - r)) * (dy - (h - r))));

            double t = clearH > 0 ? smoothstep(Math.min(1, dy / clearH)) : 1;
            int a = (int) Math.round(body.a * (topAlpha + (1 - topAlpha) * t));
            tmp.set(body.r, body.g, body.b, a);

            int l = m.vert(x + inset, y + dy, tmp);
            int rr = m.vert(x + w - inset, y + dy, tmp);
            if (prevL >= 0) m.quad(prevL, l, rr, prevR);
            prevL = l;
            prevR = rr;
            last = dy;
        }
    }

    /** A rounded rectangle with a vertical colour gradient (top -> bottom), fully opaque rows. */
    public static void gradient(Sink renderer, double x, double y, double w, double h, double r, Color top, Color bottom) {
        if (w <= 0 || h <= 0) return;
        r = Math.max(0, Math.min(r, Math.min(w, h) / 2));
        Sink m = renderer;

        int rows = CORNER_SEGMENTS * 2 + 2;
        m.reserve(rows * 2, rows * 6);
        int prevL = -1, prevR = -1;
        for (int i = 0; i < rows; i++) {
            double dy;
            if (i <= CORNER_SEGMENTS) dy = r * (1 - Math.cos(Math.PI / 2 * i / CORNER_SEGMENTS));
            else dy = h - r * (1 - Math.cos(Math.PI / 2 * (rows - 1 - i) / CORNER_SEGMENTS));

            double inset = 0;
            if (dy < r) inset = r - Math.sqrt(Math.max(0, r * r - (r - dy) * (r - dy)));
            else if (dy > h - r) inset = r - Math.sqrt(Math.max(0, r * r - (dy - (h - r)) * (dy - (h - r))));

            double t = dy / h;
            tmp.set(lerp(top.r, bottom.r, t), lerp(top.g, bottom.g, t), lerp(top.b, bottom.b, t), lerp(top.a, bottom.a, t));
            int l = m.vert(x + inset, y + dy, tmp);
            int rr = m.vert(x + w - inset, y + dy, tmp);
            if (prevL >= 0) m.quad(prevL, l, rr, prevR);
            prevL = l;
            prevR = rr;
        }
    }

    /**
     * A rounded rectangle filled with the LED's colours running left to right (voxelbit's selected tab / slider fill):
     * {@code span} of the four-stop loop across its width (0.5 = two colours, not the whole rainbow), flowing at
     * 0.25 rev/s, {@code phase} shifting it. Opacity {@code alpha} (0..1).
     */
    public static void ledFill(Sink renderer, double x, double y, double w, double h, double r, double alpha, double span, double phase) {
        if (w <= 0 || h <= 0 || alpha <= 0) return;
        r = Math.max(0, Math.min(r, Math.min(w, h) / 2));
        Sink m = renderer;

        // Columns: down each end's curve, every ~6 px between.
        int mid = Math.max(1, (int) ((w - 2 * r) / 6));
        int cols = (CORNER_SEGMENTS + 1) * 2 + mid;
        double[] xs = new double[cols];
        int n = 0;
        for (int i = 0; i <= CORNER_SEGMENTS; i++) xs[n++] = r * (1 - Math.cos(Math.PI / 2 * i / CORNER_SEGMENTS));
        for (int i = 1; i < mid; i++) xs[n++] = r + (w - 2 * r) * i / mid;
        for (int i = CORNER_SEGMENTS; i >= 0; i--) xs[n++] = w - r * (1 - Math.cos(Math.PI / 2 * i / CORNER_SEGMENTS));

        double flow = clock() * 0.25;
        int a = (int) Math.round(255 * Math.min(1, alpha));

        m.reserve(n * 2, n * 6);
        int prevT = -1, prevB = -1;
        double last = -1;
        for (int i = 0; i < n; i++) {
            double dx = xs[i];
            if (prevT >= 0 && dx - last < 0.01) continue;

            double inset = 0;
            if (dx < r) inset = r - Math.sqrt(Math.max(0, r * r - (r - dx) * (r - dx)));
            else if (dx > w - r) inset = r - Math.sqrt(Math.max(0, r * r - (dx - (w - r)) * (dx - (w - r))));

            ledColor(frac(dx / w * span + flow + phase));
            tmp.a = a;
            int t = m.vert(x + dx, y + inset, tmp);
            int b = m.vert(x + dx, y + h - inset, tmp);
            if (prevT >= 0) m.quad(prevT, prevB, b, t);
            prevT = t;
            prevB = b;
            last = dx;
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Anti-aliased discs (the title screen's icon circles, 2026-12-03)

    // A "paint" = the colour at a point: (x, y) -> ARGB packed in a double (java.util.function.DoubleBinaryOperator, not
    // an interface of our own: a NEW class can't be live-swapped into a running game, a lambda of a JDK type can).
    private static double argb(int r, int g, int b, int a) {
        return ((long) (a & 255) << 24) | (r & 255) << 16 | (g & 255) << 8 | (b & 255);
    }

    private static void unpack(double v, Color out) {
        long c = (long) v;
        out.set((int) (c >> 16) & 255, (int) (c >> 8) & 255, (int) c & 255, (int) (c >> 24) & 255);
    }

    /**
     * An ANTI-ALIASED DISC centred (cx, cy), radius r: a polar mesh (a point every ~3 units round, 6 rings in) whose
     * colours come from {@code paint}, its edge a {@code feather}-wide band fading to clear -- no stair steps. Every disc
     * of the same centre and radius shares the same points, so layers (glass, then the LED fill) cover exactly the same
     * area: the glass never peeks out past the fill (user 2026-12-03: "fix the noise around the text and icon").
     */
    public static void disc(Sink m, double cx, double cy, double r, double feather, java.util.function.DoubleBinaryOperator paint) {
        if (r <= 0) return;
        int n = Math.max(32, (int) Math.ceil(2 * Math.PI * r / 3));
        final int rings = 6;
        double rin = Math.max(0, r - feather / 2), rout = r + feather / 2;
        m.reserve(1 + n * (rings + 1), n * (rings + 1) * 6);
        unpack(paint.applyAsDouble(cx, cy), tmp);
        int centre = m.vert(cx, cy, tmp);
        int[] prev = null;
        for (int k = 1; k <= rings + 1; k++) {
            double rk = k <= rings ? rin * k / rings : rout;
            int[] cur = new int[n];
            for (int i = 0; i < n; i++) {
                double a = 2 * Math.PI * i / n, x = cx + Math.cos(a) * rk, y = cy + Math.sin(a) * rk;
                unpack(paint.applyAsDouble(x, y), tmp);
                if (k == rings + 1) tmp.a = 0;
                cur[i] = m.vert(x, y, tmp);
            }
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                // (wound TL, BL, BR, TR as Meteor's quads: culling-safe)
                if (prev == null) m.quad(centre, cur[j], cur[i], cur[i]);
                else m.quad(prev[j], cur[j], cur[i], prev[i]);
            }
            prev = cur;
        }
    }

    /** {@link #glass}'s look as a paint for a disc whose top is {@code top}: {@code topAlpha} x at the top, full by {@code clearH}. */
    public static java.util.function.DoubleBinaryOperator glassPaint(Color body, double top, double topAlpha, double clearH) {
        int r = body.r, g = body.g, b = body.b, a = body.a;
        return (x, y) -> {
            double t = clearH > 0 ? smoothstep(Math.max(0, Math.min(1, (y - top) / clearH))) : 1;
            return argb(r, g, b, (int) Math.round(a * (topAlpha + (1 - topAlpha) * t)));
        };
    }

    /** {@link #ledFill}'s look as a paint over [left, left + w]. */
    public static java.util.function.DoubleBinaryOperator ledFillPaint(double left, double w, double alpha, double span, double phase) {
        double flow = clock() * 0.25;
        int a = (int) Math.round(255 * Math.max(0, Math.min(1, alpha)));
        return (x, y) -> {
            ledColor(frac((x - left) / w * span + flow + phase));
            return argb(tmp.r, tmp.g, tmp.b, a);
        };
    }

    /**
     * {@link #led}'s comet round a circle, ANTI-ALIASED: a band {@code width} wide inside radius r, both its edges
     * feathered over {@code feather}, a point every ~3 units round (smooth glow, smooth motion).
     */
    public static void ledCircle(Sink m, double cx, double cy, double r, double width, double feather, double periodS, double phase) {
        int n = Math.max(48, (int) Math.ceil(2 * Math.PI * r / 3));
        double time = clock();
        double head = frac(time / periodS + phase), flow = time * 0.25;
        double halo = width * 2.5 + feather * 2; // (as led(): a soft halo out past the edge, a little inwards)
        double[] radii = {r + feather / 2 + halo, r + feather / 2, r - feather / 2, r - width + feather / 2, r - width - feather / 2, r - width - feather / 2 - halo * 0.4};
        double[] share = {0, 0.30, 1, 1, 0.14, 0};
        double total = 2 * Math.PI * r;
        m.reserve((n + 1) * radii.length, n * 6 * (radii.length - 1));
        int[] prev = null;
        for (int k = 0; k <= n; k++) {
            double t = (double) (k % n) / n;
            double behind = frac(head - t);
            double lit = comet(behind, total);
            ledColor(frac(t + flow));
            hot(behind);
            double ang = Math.PI + 2 * Math.PI * t; // (from the left, clockwise on screen -- as led()'s path)
            int[] cur = new int[radii.length];
            for (int j = 0; j < radii.length; j++) {
                tmp.a = (int) Math.round(255 * lit * share[j]);
                cur[j] = m.vert(cx + Math.cos(ang) * radii[j], cy + Math.sin(ang) * radii[j], tmp);
            }
            if (prev != null)
                for (int j = 0; j < radii.length - 1; j++) m.quad(prev[j], prev[j + 1], cur[j + 1], cur[j]);
            prev = cur;
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Shadow

    /** Soft shadow: {@code rings} rings outside the outline, each {@code step} wide, alpha from {@code maxAlpha} to 0. */
    public static void shadow(Sink renderer, double x, double y, double w, double h, double r, int rings, double step, int maxAlpha) {
        for (int i = 0; i < rings; i++) {
            double f = 1 - (double) i / rings;
            int a = (int) Math.round(maxAlpha * f * f);
            if (a <= 0) continue;
            double o0 = i * step, o1 = (i + 1) * step;
            ring(renderer, x - o0, y - o0, w + o0 * 2, h + o0 * 2, r + o0, step, 0, 0, 0, a, a);
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // LED

    /**
     * voxelbit's LED round a rounded rectangle: a comet (head round the edge every {@code periodS}, tail 40% of the way
     * round, the rest dark), its colour flowing through the four stops. {@code phase} staggers neighbours.
     */
    public static void led(Sink renderer, double x, double y, double w, double h, double r, double width, double periodS, double phase) {
        led(renderer, x, y, w, h, r, width, periodS, phase, 1.0 / Math.max(1, meteordevelopment.meteorclient.MeteorClient.mc.getWindow().getGuiScale())); // (VoxelbitUi draws in GUI units: 1 px)
    }

    public static void led(GuiRenderer r, double x, double y, double w, double h, double rad, double width, double periodS, double phase, double feather) {
        led(sink(r), x, y, w, h, rad, width, periodS, phase, feather);
    }

    /**
     * THE LED, upgraded (user 12-03 "upgrade the quality of our led"): a band {@code width} wide just inside the outline,
     * <ul>
     * <li>anti-aliased -- both edges fade over {@code feather} (1 px) instead of a hard stair-stepped edge;</li>
     * <li>a soft HALO -- the light bleeding out past the edge, ~2.5x the band, fading to nothing (and a little inwards);</li>
     * <li>a HOT HEAD -- the comet's front runs towards white, and fades in over a short lead instead of a hard cut;</li>
     * <li>smooth -- a point every ~4 units round and a nanosecond clock (the millisecond one stepped ~16 ms on Windows).</li>
     * </ul>
     */
    public static void led(Sink renderer, double x, double y, double w, double h, double r, double width, double periodS, double phase, double feather) {
        int n = path(x + width / 2, y + width / 2, w - width, h - width, Math.max(0, r - width / 2), true);
        if (n < 3) return;

        // Arc length of each point.
        double[] s = new double[n + 1];
        for (int i = 1; i <= n; i++) s[i] = s[i - 1] + Math.hypot(px[i % n] - px[i - 1], py[i % n] - py[i - 1]);
        double total = s[n];
        if (total <= 0) return;

        double time = clock();
        double head = frac(time / periodS + phase);
        double flow = time * 0.25;
        double halo = width * 2.5 + feather * 2;
        // Offsets along the outward normal, outside -> inside, and each one's share of the lit alpha.
        double hw = width / 2;
        double[] off = {hw + feather + halo, hw + feather, hw, -hw, -hw - feather, -hw - feather - halo * 0.4};
        double[] share = {0, 0.30, 1, 1, 0.14, 0};

        Sink m = renderer;
        m.reserve((n + 1) * off.length, n * 6 * (off.length - 1));
        int[] prev = null;
        for (int k = 0; k <= n; k++) {
            int i = k % n;
            double t = s[k] / total;
            double lit = comet(frac(head - t), total);
            ledColor(frac(t + flow));
            hot(frac(head - t));

            // Normal at this point (average of the two neighbouring segments), pointing outwards.
            int a = (i - 1 + n) % n, b = (i + 1) % n;
            double tx = px[b] - px[a], ty = py[b] - py[a];
            double len = Math.hypot(tx, ty);
            double nx = len > 0 ? ty / len : 0, ny = len > 0 ? -tx / len : 0;

            int[] cur = new int[off.length];
            for (int j = 0; j < off.length; j++) {
                tmp.a = (int) Math.round(255 * lit * share[j]);
                cur[j] = m.vert(px[i] + nx * off[j], py[i] + ny * off[j], tmp);
            }
            if (prev != null)
                for (int j = 0; j < off.length - 1; j++) m.quad(prev[j], prev[j + 1], cur[j + 1], cur[j]);
            prev = cur;
        }
    }

    /**
     * The comet's brightness at {@code behind} (0..1 of the way round behind the head): full at the head, a smooth tail
     * 40% of the way round, and a short soft lead-in just ahead of the head (~6 units of arc) so the front is not cut.
     */
    private static double comet(double behind, double total) {
        double lead = Math.min(0.05, 6.0 / Math.max(1, total));
        if (behind > 1 - lead) { // just ahead of the head
            double f = (behind - (1 - lead)) / lead; // 0 far ahead .. 1 at the head
            return f * f * (3 - 2 * f);
        }
        if (behind >= 0.4) return 0;
        double g = 1 - behind / 0.4;
        return g * g * (3 - 2 * g);
    }

    /** The hot head: tmp's colour pushed towards white over the first 6% behind the head. */
    private static void hot(double behind) {
        double w = behind < 0.06 ? 0.55 * (1 - behind / 0.06) : behind > 0.97 ? 0.55 * (behind - 0.97) / 0.03 : 0;
        if (w <= 0) return;
        tmp.set(lerp(tmp.r, 255, w), lerp(tmp.g, 255, w), lerp(tmp.b, 255, w), tmp.a);
    }

    /** One smooth clock for every LED, in seconds (epoch-anchored, nanosecond-stepped). */
    private static double clock() {
        if (clockNano0 == 0) {
            clockNano0 = System.nanoTime();
            clockMs0 = System.currentTimeMillis();
        }
        return clockMs0 / 1000.0 + (System.nanoTime() - clockNano0) / 1e9;
    }

    private static long clockNano0, clockMs0;

    // ---------------------------------------------------------------------------------------------------------------
    // Helpers

    /** A ring between the rounded outline and the same outline grown by {@code thickness} (outwards). */
    private static void ring(Sink renderer, double x, double y, double w, double h, double r, double thickness, int cr, int cg, int cb, int aIn, int aOut) {
        int n = path(x, y, w, h, r, false);
        if (n < 3) return;
        double[] ix = java.util.Arrays.copyOf(px, n), iy = java.util.Arrays.copyOf(py, n);
        path(x - thickness, y - thickness, w + thickness * 2, h + thickness * 2, r + thickness, false); // same point count: no edge cuts

        Sink m = renderer;
        m.reserve((n + 1) * 2, n * 6);
        int prevI = -1, prevO = -1;
        for (int k = 0; k <= n; k++) {
            int i = k % n;
            tmp.set(cr, cg, cb, aIn);
            int vi = m.vert(ix[i], iy[i], tmp);
            tmp.set(cr, cg, cb, aOut);
            int vo = m.vert(px[i], py[i], tmp);
            if (prevI >= 0) m.quad(prevI, vi, vo, prevO);
            prevI = vi;
            prevO = vo;
        }
    }

    /**
     * The rounded rectangle's outline into px/py, clockwise from the top-left corner's start; the straight edges are
     * cut every ~8 px so the LED's colour can change along them. Returns the point count.
     */
    private static int path(double x, double y, double w, double h, double r, boolean cutEdges) {
        if (w <= 0 || h <= 0) return 0;
        r = Math.max(0, Math.min(r, Math.min(w, h) / 2));
        int n = 0;
        double[][] corners = {{x + r, y + r, Math.PI}, {x + w - r, y + r, Math.PI * 1.5}, {x + w - r, y + h - r, 0}, {x + r, y + h - r, Math.PI * 0.5}};
        // The LED (cutEdges) also cuts its round ends every ~4 units of arc: the comet's glow is per point, and a circle
        // (all corners, no straight edge) with 8 points a quarter stepped round in visible jumps (user 2026-12-03, the title
        // circles: "the led going around it is choppy and not smooth"). Filled shapes keep 8 a quarter (ring() needs the
        // inner and outer paths to have the same count).
        int segs = cutEdges ? Math.max(CORNER_SEGMENTS, (int) Math.ceil(r * Math.PI / 2 / 4)) : CORNER_SEGMENTS;
        for (int c = 0; c < 4; c++) {
            double cx = corners[c][0], cy = corners[c][1], a0 = corners[c][2];
            for (int i = 0; i <= segs; i++) {
                double a = a0 + Math.PI / 2 * i / segs;
                n = put(n, cx + Math.cos(a) * r, cy + Math.sin(a) * r);
            }
            // The straight edge to the next corner.
            double[] next = corners[(c + 1) % 4];
            double na = next[2];
            double ex = next[0] + Math.cos(na) * r, ey = next[1] + Math.sin(na) * r;
            double sx = px[n - 1], sy = py[n - 1];
            int cuts = cutEdges ? (int) (Math.hypot(ex - sx, ey - sy) / 4) : 0; // (every ~4 units: a smooth glow along the edge, user 12-03)
            for (int i = 1; i <= cuts; i++) n = put(n, sx + (ex - sx) * i / (cuts + 1), sy + (ey - sy) * i / (cuts + 1));
        }
        return n;
    }

    private static int put(int n, double x, double y) {
        if (n >= px.length) {
            px = java.util.Arrays.copyOf(px, px.length * 2);
            py = java.util.Arrays.copyOf(py, py.length * 2);
        }
        px[n] = x;
        py[n] = y;
        return n + 1;
    }

    /** The LED colour at {@code f} (0..1 round the four stops, looping; lifted 25% towards white) into {@code out}. */
    public static void ledColorAt(double f, Color out) {
        ledColor(frac(f));
        out.set(tmp.r, tmp.g, tmp.b, 255);
    }

    /** The LED colour at {@code f} (0..1 round the four stops, looping) into tmp, lifted 25% towards white. */
    private static void ledColor(double f) {
        double p = f * LED.length;
        int i0 = (int) Math.floor(p) % LED.length, i1 = (i0 + 1) % LED.length;
        double t = p - Math.floor(p);
        t = t * t * (3 - 2 * t);
        int r = lerp(LED[i0][0], LED[i1][0], t), g = lerp(LED[i0][1], LED[i1][1], t), b = lerp(LED[i0][2], LED[i1][2], t);
        tmp.set(lerp(r, 255, 0.25), lerp(g, 255, 0.25), lerp(b, 255, 0.25), 255);
    }

    private static int lerp(int a, int b, double t) {
        return (int) Math.round(a + (b - a) * t);
    }

    private static double smoothstep(double t) {
        t = Math.max(0, Math.min(1, t));
        return t * t * (3 - 2 * t);
    }

    private static double frac(double v) {
        return v - Math.floor(v);
    }
}
