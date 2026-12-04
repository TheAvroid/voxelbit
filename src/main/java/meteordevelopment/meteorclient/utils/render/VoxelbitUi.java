/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import com.mojang.blaze3d.vertex.VertexConsumer;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass;
import meteordevelopment.meteorclient.mixin.GuiGraphicsExtractorAccessor;
import meteordevelopment.meteorclient.utils.render.color.Color;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.navigation.ScreenRectangle;
import net.minecraft.client.gui.render.TextureSetup;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.client.renderer.state.gui.GuiElementRenderState;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.FontDescription;
import net.minecraft.network.chat.Style;
import net.minecraft.util.ARGB;
import org.joml.Matrix3x2f;
import org.jspecify.annotations.Nullable;

import java.util.Arrays;
import java.util.Locale;
import java.util.Map;
import java.util.WeakHashMap;

/**
 * BitClient: EVERY vanilla menu in voxelbit's clothes (user 2026-12-02: "update every ui in the game with our ui" ...
 * "change it to the voxelbit styling"). The same shapes as the mod list and the title screen (VoxelbitGlass: glass that
 * clears toward its top, shadow rings outside, the LED comet, the LED fill), but drawn INSIDE Minecraft's own GUI pass
 * as a {@link GuiElementRenderState} mesh -- so they sit in the vanilla layering (icons and text land on top, lists clip
 * them, tooltips and popups stay above). Labels are Jost capitals with voxelbit's tracking, through the vanilla text
 * path (the bitclient:jost font provider). Hooks: VoxelbitWidgetMixin and friends.
 */
public final class VoxelbitUi {
    private static final FontDescription JOST = new FontDescription.Resource(MeteorClient.identifier("jost"));
    private static final Style JOST_STYLE = Style.EMPTY.withFont(JOST);

    /** voxelbit's glass: rgb (1,1,2)/255. */
    private static final Color tmp = new Color();
    private static final Color KNOB_TOP = new Color(255, 255, 255, 255), KNOB_BOTTOM = new Color(196, 198, 204, 255);

    /** Per-widget state: [0] hover ease, [1] lift ease, [2] lift now (GUI px, negative = up). */
    /** EVERY LED's width, GUI units: the builds pill's (2 x the old 0.55 -- user 12-03 "make every LED the same thickness"). */
    public static final double LED_W = 1.1;

    private static final Map<Object, double[]> STATE = new WeakHashMap<>();
    /** Screen titles (the header StringWidgets), marked by VoxelbitTitleHeaderMixin. */
    public static final Map<Object, Boolean> TITLES = new WeakHashMap<>();
    private static long lastFrameNanos;
    private static double frameDt;

    /** The graphics of the widget being drawn (AbstractWidget.extractRenderState), for hooks that are not handed it. */
    public static @Nullable GuiGraphicsExtractor graphics;

    private VoxelbitUi() {}

    /** Once a frame (GuiRendererMixin). */
    public static void frame() {
        long now = System.nanoTime();
        frameDt = lastFrameNanos == 0 ? 0 : Math.min(0.1, (now - lastFrameNanos) / 1e9);
        lastFrameNanos = now;
        VoxelbitText.reset();
    }

    // =================================================================================================================
    // The in-pass mesh

    /** A colour mesh in Minecraft's GUI pass: GUI pipeline, quads, the pose and scissor of when it was begun. */
    public static final class Mesh implements VoxelbitGlass.Sink, GuiElementRenderState {
        private float[] xs = new float[256], ys = new float[256];
        private int[] cols = new int[256];
        private int n;
        private int[] quads = new int[512];
        private int qn;
        private final Matrix3x2f pose;
        private final @Nullable ScreenRectangle scissor;
        private @Nullable ScreenRectangle bounds;

        private Mesh(Matrix3x2f pose, @Nullable ScreenRectangle scissor) {
            this.pose = pose;
            this.scissor = scissor;
        }

        @Override
        public int vert(double x, double y, Color c) {
            if (n == xs.length) {
                xs = Arrays.copyOf(xs, n * 2);
                ys = Arrays.copyOf(ys, n * 2);
                cols = Arrays.copyOf(cols, n * 2);
            }
            xs[n] = (float) x;
            ys[n] = (float) y;
            cols[n] = ARGB.color(c.a, c.r, c.g, c.b);
            return n++;
        }

        @Override
        public void quad(int a, int b, int c, int d) {
            if (qn + 4 > quads.length) quads = Arrays.copyOf(quads, quads.length * 2);
            quads[qn++] = a;
            quads[qn++] = b;
            quads[qn++] = c;
            quads[qn++] = d;
        }

        @Override
        public void buildVertices(VertexConsumer vc) {
            for (int i = 0; i < qn; i++) {
                int v = quads[i];
                vc.addVertexWith2DPose(pose, xs[v], ys[v]).setColor(cols[v]);
            }
        }

        @Override
        public RenderPipeline pipeline() {
            return RenderPipelines.GUI;
        }

        @Override
        public TextureSetup textureSetup() {
            return TextureSetup.noTexture();
        }

        @Override
        public @Nullable ScreenRectangle scissorArea() {
            return scissor;
        }

        @Override
        public @Nullable ScreenRectangle bounds() {
            return bounds;
        }

        /** Hands the mesh to the GUI pass (nothing if empty or clipped away). */
        public void submit(GuiGraphicsExtractor g) {
            if (qn == 0) return;
            float x0 = Float.MAX_VALUE, y0 = Float.MAX_VALUE, x1 = -Float.MAX_VALUE, y1 = -Float.MAX_VALUE;
            for (int i = 0; i < n; i++) {
                x0 = Math.min(x0, xs[i]);
                y0 = Math.min(y0, ys[i]);
                x1 = Math.max(x1, xs[i]);
                y1 = Math.max(y1, ys[i]);
            }
            int bx = (int) Math.floor(x0), by = (int) Math.floor(y0);
            ScreenRectangle r = new ScreenRectangle(bx, by, Math.max(1, (int) Math.ceil(x1) - bx), Math.max(1, (int) Math.ceil(y1) - by)).transformMaxBounds(pose);
            bounds = scissor != null ? scissor.intersection(r) : r;
            if (bounds == null) return;
            ((GuiGraphicsExtractorAccessor) g).getGuiRenderState().addGuiElement(this);
        }
    }

    public static Mesh mesh(GuiGraphicsExtractor g) {
        return new Mesh(new Matrix3x2f(g.pose()), ((GuiGraphicsExtractorAccessor) g).getScissorStack().peek());
    }

    // =================================================================================================================
    // State

    private static double[] state(Object key) {
        return STATE.computeIfAbsent(key, k -> new double[3]);
    }

    /** Eases the hover (and, if {@code lifts}, voxelbit's hover lift: 0.24 of half the height, ~0.08 s). */
    private static double[] hover(Object key, boolean hovered, boolean lifts, double h) {
        double[] s = state(key);
        s[0] = Math.max(0, Math.min(1, s[0] + frameDt * (hovered ? 7 : -5)));
        if (lifts) {
            boolean pressed = hovered && Minecraft.getInstance().mouseHandler.isLeftPressed();
            s[1] += ((hovered && !pressed ? 1 : 0) - s[1]) * (1 - Math.exp(-frameDt / 0.08));
            double e = s[1] * s[1] * (3 - 2 * s[1]);
            s[2] = -(h * 0.5) * 0.24 * e;
        } else {
            s[2] = 0;
        }
        return s;
    }

    /** The widget's current hover lift (GUI px). */
    public static double lift(Object key) {
        double[] s = STATE.get(key);
        return s == null ? 0 : s[2];
    }

    private static double smooth(double t) {
        return t * t * (3 - 2 * t);
    }

    // =================================================================================================================
    // Widgets

    /**
     * A BUTTON: the title screen's pill -- dark glass (0.80, 0.90 hovered), soft shadow, the LED comet round it, the LED
     * fill fading in on hover, lifting on hover. Square buttons (icons) are discs.
     */
    public static void button(GuiGraphicsExtractor g, AbstractWidget w) {
        double x = w.getX(), y = w.getY(), bw = w.getWidth(), bh = w.getHeight();
        double a = w.getAlpha();
        if (a <= 0.01) return;
        boolean active = w.isActive();
        boolean square = Math.abs(bw - bh) < 1;
        double[] s = hover(w, active && w.isHoveredOrFocused(), !square, bh);
        double hov = smooth(s[0]);
        y += s[2];
        double r = bh / 2;
        double phase = (x + y) * 0.003;

        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 8, 0.45, (int) (34 * a));
        tmp.set(1, 1, 2, (int) Math.round(255 * a * (active ? 0.80 + 0.10 * hov : 0.80))); // (a button that is off: the same glass, user 12-02 -- only its text dims, no LED)
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.45, bh * 0.6);
        if (active) {
            if (hov > 0 && !square) VoxelbitGlass.glass(m, x, y, bw, bh, r, new Color(255, 255, 255, (int) Math.round(245 * hov * a)), 0.45, bh * 0.6); // hovered: WHITES OUT (white glass, clear at the top; label goes black) -- as the builds pills, user 12-03
            if (a > 0.5) VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, phase);
        }
        m.submit(g);
    }

    /**
     * The GAME MENU (pause screen) CENTRED (user 2026-12-03: "make the game menu centered on the screen"): vanilla puts
     * its title at y 40 and its pills at 25% of the height; here the block from the title's top to the last pill's foot
     * is moved, as one, to the middle of the screen -- the title keeps its gap above the pills. (VoxelbitPauseMenuMixin,
     * after init; a pause screen without its menu -- F3+Esc -- has no pills and is left alone.)
     */
    public static void centrePauseMenu(net.minecraft.client.gui.screens.PauseScreen screen) {
        AbstractWidget title = null;
        java.util.List<AbstractWidget> pills = new java.util.ArrayList<>();
        int top = Integer.MAX_VALUE, bottom = Integer.MIN_VALUE;
        for (var child : screen.children()) {
            if (child instanceof net.minecraft.client.gui.components.StringWidget s && s.getMessage().equals(screen.getTitle())) title = s;
            else if (child instanceof net.minecraft.client.gui.components.AbstractButton b && b.visible) {
                pills.add(b);
                top = Math.min(top, b.getY());
                bottom = Math.max(bottom, b.getY() + b.getHeight());
            }
        }
        if (pills.isEmpty()) return;
        int blockTop = title != null ? Math.min(title.getY(), top) : top;
        int dy = (screen.height - (bottom - blockTop)) / 2 - blockTop;
        if (dy == 0) return;
        for (AbstractWidget w : pills) w.setY(w.getY() + dy);
        if (title != null) title.setY(title.getY() + dy);
    }

    /**
     * An ICON CIRCLE (the title screen's buttons since 2026-12-03 -- user: "change the pills to icon circles instead, below
     * the mango. fetch modern icons"): the pill's look on a disc -- dark glass, soft shadow, the LED comet round the rim, the
     * LED fill fading in on hover, lifting on hover -- with a white icon on it, after the glass so it sits on top.
     * Built in SCREEN PIXELS (the pose scaled by 1/guiScale), as the title pills were: the LED's points every few pixels
     * round the rim (user: "the led going around it is choppy and not smooth"), shadow / LED widths in pixels, and the
     * icon drawn 1:1 on whole pixels from a texture made at exactly its size ({@code iconAt.apply(px)} -- a 128 px icon
     * shrunk by the GPU left "noise" round its edges). The name under it is drawn by the caller (VoxelbitTitleScreen,
     * smooth Meteor text), see {@link #hoverEase}.
     */
    public static void circleButton(GuiGraphicsExtractor g, AbstractWidget w, java.util.function.@Nullable IntFunction<net.minecraft.resources.Identifier> iconAt, double iconFrac) {
        double a = w.getAlpha();
        if (a <= 0.01) return;
        float gs = (float) Minecraft.getInstance().getWindow().getGuiScale();
        boolean active = w.isActive();
        double[] s = hover(w, active && w.isHoveredOrFocused(), true, w.getHeight());
        double hov = smooth(s[0]);
        double d = w.getHeight() * gs, r = d / 2;
        double x = w.getX() * gs, y = Math.round((w.getY() + s[2]) * gs);
        double phase = (x + y) * 0.0004;

        var pose = g.pose();
        pose.pushMatrix();
        pose.scale(1f / gs, 1f / gs);
        // Every layer an ANTI-ALIASED disc on the same points (VoxelbitGlass.disc / ledCircle -- user 2026-12-03: "noise is
        // still there": the glass and the fill were two different polygons with hard edges, the dark glass showing in
        // specks past the fill's rim)
        double cx = x + r, cy = y + r, feather = 1.2;
        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, d, d, r, 10, Math.max(1, gs * 0.45), (int) (34 * a));
        Color body = new Color(1, 1, 2, (int) Math.round(255 * a * (active ? 0.80 + 0.10 * hov : 0.80)));
        VoxelbitGlass.disc(m, cx, cy, r, feather, VoxelbitGlass.glassPaint(body, y, 0.45, d * 0.6));
        if (active) {
            if (hov > 0) VoxelbitGlass.disc(m, cx, cy, r, feather, VoxelbitGlass.glassPaint(new Color(255, 255, 255, (int) Math.round(245 * hov * a)), y, 0.45, d * 0.6)); // hovered: WHITES OUT, the icon goes black (user 12-03)
            if (a > 0.5) VoxelbitGlass.ledCircle(m, cx, cy, r, LED_W * gs, feather, 3.0, phase); // (the BUILDS pill's LED: 2 x 0.55 GUI units, in px -- user 12-03)
        }
        m.submit(g);

        if (iconAt != null) {
            int px = (int) Math.round(d * iconFrac);
            net.minecraft.resources.Identifier icon = px > 0 ? iconAt.apply(px) : null;
            if (icon != null) {
                int ix = (int) Math.round(x + r - px / 2.0), iy = (int) Math.round(y + r - px / 2.0);
                int ink = active ? (int) Math.round(255 * (1 - hov)) : 255; // (white -> black as the circle whites out)
                g.blit(RenderPipelines.GUI_TEXTURED, icon, ix, iy, 0f, 0f, px, px, px, px, px, px,
                    ARGB.color((int) Math.round(255 * a * (active ? 0.92 + 0.08 * hov : 0.45)), ink, ink, ink));
            }
        }
        pose.popMatrix();
    }

    /** A widget's hover ease, smoothed (0..1), as the last circleButton / button draw left it. */
    public static double hoverEase(Object key) {
        double[] s = STATE.get(key);
        return s == null ? 0 : smooth(s[0]);
    }

    /**
     * A MESSAGE (GenericMessageScreen -- "PREPARING RESOURCES", "SAVING WORLD", "CONNECTING"...; user 2026-12-02, its
     * vanilla black box narrower than our Jost capitals: "design it with our ui design style"): one of our pills, fitted
     * to the words -- the title pills' dark glass, soft shadow and LED comet round the rim (the comet running says "wait"),
     * the label in Jost capitals at the buttons' size, half the pill's height of air at each end. Centred where vanilla
     * centred its box.
     */
    public static void message(GuiGraphicsExtractor g, AbstractWidget w) {
        double a = w.getAlpha();
        if (a <= 0.01) return;
        String text = caps(w.getMessage());
        double bh = 20, size = 0.8, pad = bh * 0.75;
        double bw = jostWidth(text) * size + 2 * pad;
        double cx = w.getX() + w.getWidth() / 2.0, cy = w.getY() + w.getHeight() / 2.0;
        double x = cx - bw / 2, y = cy - bh / 2, r = bh / 2;

        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 8, 0.45, (int) (34 * a));
        tmp.set(1, 1, 2, (int) Math.round(255 * a * 0.80));
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.45, bh * 0.6);
        VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, 0);
        m.submit(g);
        jost(g, text, x + pad, y, bw - 2 * pad, bh, size, ARGB.color((int) Math.round(255 * a), 255, 255, 255));
    }

    /**
     * A STATUS PILL at (cx, y) -- the message pill's look (dark glass, soft shadow, the LED comet running round it: "busy"),
     * fitted to `text` in Jost capitals, at `alpha`. The Baritone status line (BaritoneBits).
     */
    public static void statusPill(GuiGraphicsExtractor g, String text, double cx, double y, double alpha) {
        if (alpha <= 0.01 || text.isEmpty()) return;
        double bh = 16, size = 0.62, pad = bh * 0.75;
        double bw = jostWidth(text) * size + 2 * pad;
        double x = cx - bw / 2, r = bh / 2;
        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 8, 0.45, (int) (34 * alpha));
        tmp.set(1, 1, 2, (int) Math.round(255 * alpha * 0.80));
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.45, bh * 0.6);
        VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, 0);
        m.submit(g);
        jost(g, text, x + pad, y, bw - 2 * pad, bh, size, ARGB.color((int) Math.round(255 * alpha), 255, 255, 255));
    }

    /** A SLIDER: a glass track, the LED fill up to the value, voxelbit's white knob (white -> light grey, top to bottom). */
    public static void slider(GuiGraphicsExtractor g, AbstractWidget w, double value) {
        double x = w.getX(), y = w.getY(), bw = w.getWidth(), bh = w.getHeight();
        double a = w.getAlpha();
        if (a <= 0.01) return;
        boolean active = w.isActive();
        double[] s = hover(w, active && w.isHoveredOrFocused(), false, bh);
        double hov = smooth(s[0]);
        double r = bh / 2;
        double knob = bh - 4;
        double kx = x + 2 + Math.max(0, Math.min(1, value)) * (bw - 4 - knob);

        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 8, 0.45, (int) (34 * a));
        tmp.set(1, 1, 2, (int) Math.round(255 * a * (active ? 0.80 + 0.10 * hov : 0.80))); // (a button that is off: the same glass, user 12-02 -- only its text dims, no LED)
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.45, bh * 0.6);
        if (active) VoxelbitGlass.ledFill(m, x + 2, y + 2, kx + knob - (x + 2), bh - 4, (bh - 4) / 2, 0.75 * a, 0.5, (x + y) * 0.003);
        KNOB_TOP.a = KNOB_BOTTOM.a = (int) (255 * a * (active ? 1 : 0.5));
        VoxelbitGlass.gradient(m, kx, y + 2, knob, knob, knob / 2, KNOB_TOP, KNOB_BOTTOM);
        if (active && hov > 0) VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, (x + y) * 0.003);
        m.submit(g);
    }

    /** A CHECKBOX: a rounded glass square, filled with the LED's colours when ticked, the LED comet when hovered. */
    public static void checkbox(GuiGraphicsExtractor g, AbstractWidget w, int x, int y, int size, boolean selected) {
        double a = w.getAlpha();
        if (a <= 0.01) return;
        double[] s = hover(w, w.isActive() && w.isHoveredOrFocused(), false, size);
        double hov = smooth(s[0]);
        double r = size * 0.32;

        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, size, size, r, 6, 0.45, (int) (34 * a));
        tmp.set(1, 1, 2, (int) Math.round(255 * a * (0.80 + 0.10 * hov)));
        VoxelbitGlass.glass(m, x, y, size, size, r, tmp, 0.45, size * 0.6);
        if (selected) VoxelbitGlass.ledFill(m, x + 2, y + 2, size - 4, size - 4, Math.max(0, r - 2), 0.95 * a, 0.5, (x + y) * 0.003);
        if (hov > 0 || w.isFocused()) VoxelbitGlass.led(m, x, y, size, size, r, LED_W, 3.0, (x + y) * 0.003);
        m.submit(g);
    }

    /** A TEXT FIELD: a glass pill, the LED round it when focused. */
    public static void field(GuiGraphicsExtractor g, AbstractWidget w) {
        double x = w.getX(), y = w.getY(), bw = w.getWidth(), bh = w.getHeight();
        double r = bh / 2; // (a pill, as everything else -- user 12-02 "make the select world box a pill shape")
        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 6, 0.45, 30);
        tmp.set(1, 1, 2, w.isActive() ? 215 : 140);
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.6, bh * 0.6);
        if (w.isFocused()) VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, (x + y) * 0.003);
        m.submit(g);
    }

    /** A TAB (create world...): a glass pill, the selected one filled with the LED's colours (voxelbit's top pills). */
    public static void tab(GuiGraphicsExtractor g, AbstractWidget w, boolean selected) {
        double x = w.getX() + 2, y = w.getY() + 2, bw = w.getWidth() - 4, bh = w.getHeight() - 4;
        double[] s = hover(w, w.isActive() && w.isHoveredOrFocused(), !selected, bh);
        double hov = smooth(s[0]);
        y += s[2];
        double r = bh / 2;
        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, bh, r, 8, 0.45, 34);
        tmp.set(1, 1, 2, (int) Math.round(255 * (0.80 + 0.10 * hov)));
        VoxelbitGlass.glass(m, x, y, bw, bh, r, tmp, 0.45, bh * 0.6);
        if (selected) VoxelbitGlass.ledFill(m, x, y, bw, bh, r, 0.92, 0.5, (x + y) * 0.003);
        else VoxelbitGlass.led(m, x, y, bw, bh, r, LED_W, 3.0, (x + y) * 0.003);
        m.submit(g);
    }

    /** A SCROLLBAR: the track a faint glass groove, the thumb a slim light pill. */
    public static void scrollTrack(GuiGraphicsExtractor g, int x, int y, int w, int h) {
        Mesh m = mesh(g);
        double sw = Math.max(2, w * 0.5), sx = x + (w - sw) / 2;
        tmp.set(255, 255, 255, 26);
        VoxelbitGlass.glass(m, sx, y, sw, h, sw / 2, tmp, 1, 0);
        m.submit(g);
    }

    public static void scrollThumb(GuiGraphicsExtractor g, int x, int y, int w, int h, boolean hot) {
        Mesh m = mesh(g);
        double sw = Math.max(2, w * 0.5), sx = x + (w - sw) / 2;
        tmp.set(235, 238, 245, hot ? 230 : 160);
        VoxelbitGlass.glass(m, sx, y, sw, h, sw / 2, tmp, 1, 0);
        m.submit(g);
    }

    /** A LIST's panel: dark glass over the menu (no dirt texture), rounded unless it spans the screen. */
    public static void listPanel(GuiGraphicsExtractor g, int x, int y, int w, int h, boolean inWorld) {
        Minecraft mc = Minecraft.getInstance();
        boolean full = x <= 0 && x + w >= mc.getWindow().getGuiScaledWidth();
        double r = full ? 0 : 8;
        Mesh m = mesh(g);
        tmp.set(1, 1, 2, inWorld ? 110 : 90);
        VoxelbitGlass.glass(m, x, y, w, h, r, tmp, 0.75, Math.min(h * 0.3, 40));
        m.submit(g);
    }

    /** A LIST ROW picked: a light glass pill with the LED comet round it. */
    public static void selection(GuiGraphicsExtractor g, int x, int y, int w, int h, boolean focused) {
        double r = h / 2.0; // (a pill -- user 12-02 "make the select world box a pill shape")
        Mesh m = mesh(g);
        tmp.set(255, 255, 255, focused ? 34 : 22);
        VoxelbitGlass.glass(m, x, y, w, h, r, tmp, 0.6, h * 0.6);
        VoxelbitGlass.led(m, x, y, w, h, r, LED_W, 3.0, (x + y) * 0.003);
        m.submit(g);
    }

    /**
     * THE LOADING SCREEN'S BAR as voxelbit's (engine platform/splash.h drawLedPill; user 2026-12-02: "have this be pill
     * shaped. try to match the design of the voxelbit loading screen pill"): a dark glass stadium (0.016/0.02/0.03 at
     * 0.86) with a soft shadow outside it, filled from the left with the LED's colours by place along the track, lit
     * toward white down its middle, and the LED comet running round its rim. Placed as voxelbit places it over the apple
     * video: 15 % of the screen wide (kBarW 0.30, halved over the video), 0.93 of a tenth of that tall, just under the
     * apple's foot (89 px under the middle of the 2048 x 1152 picture at its cover scale, + 3.5 % of the height).
     */
    public static void loadingPill(GuiGraphicsExtractor g, float progress, float fade) {
        if (fade <= 0.01f) return;
        double sw = g.guiWidth(), sh = g.guiHeight();
        double bw = sw * 0.30 * 0.5, cell = bw / 10.0;
        double h = Math.max(4, cell * 0.93), r = h / 2;
        double cover = Math.max(sw / 2048.0, sh / 1152.0);
        double by = 0.5 * sh + 89 * cover + 0.035 * sh;
        double cy = by + 0.32 * 0.9 * cell + 0.45 * cell;
        double x = (sw - bw) / 2, y = cy - r;
        double pad = Math.max(0.5, h * 0.18), r2 = r - pad;
        double p = Math.max(0, Math.min(1, progress));
        double fw = Math.max(2 * r2, (bw - 2 * pad) * p);

        Mesh m = mesh(g);
        VoxelbitGlass.shadow(m, x, y, bw, h, r, 10, h * 0.055, (int) (107 * fade));
        tmp.set(4, 5, 8, (int) Math.round(255 * 0.86 * fade));
        VoxelbitGlass.glass(m, x, y, bw, h, r, tmp, 1, 0);
        if (p > 0.001) {
            // (colours by place along the whole track: the span over the fill is its share of the track)
            VoxelbitGlass.ledFill(m, x + pad, y + pad, fw, h - 2 * pad, r2, fade, fw / (bw - 2 * pad), 0);
            tmp.set(255, 255, 255, (int) Math.round(255 * 0.30 * fade)); // (the lit middle, an LED strip's)
            VoxelbitGlass.glass(m, x + pad, cy - r2 * 0.32, fw, r2 * 0.64, r2 * 0.32, tmp, 1, 0);
        }
        VoxelbitGlass.led(m, x, y, bw, h, r, LED_W, 3.0, 0);
        m.submit(g);
        VoxelbitTitleShot.onLoadingFrame(progress);
    }

    /** The shade over whatever is behind a menu (the title video, or the world): voxelbit's dark glass, no texture. */
    public static void menuShade(GuiGraphicsExtractor g, int x, int y, int w, int h, boolean inWorld) {
        g.fill(x, y, x + w, y + h, ARGB.color(inWorld ? 120 : 96, 1, 1, 2));
    }

    // =================================================================================================================
    // Text

    /** The label as voxelbit writes it: capitals, without a trailing "..." / "…". */
    public static String caps(Component message) {
        // (the Multiplayer screen's heading is just MULTIPLAYER -- user 12-02 "remove the play text from multiplayer")
        if (message.getContents() instanceof net.minecraft.network.chat.contents.TranslatableContents t && "multiplayer.title".equals(t.getKey())) {
            return Component.translatable("menu.multiplayer").getString().toUpperCase(Locale.ROOT);
        }
        String s = message.getString().strip();
        while (s.endsWith(".") || s.endsWith("…")) s = s.substring(0, s.length() - 1);
        return s.toUpperCase(Locale.ROOT);
    }

    /**
     * Jost capitals with voxelbit's 0.26 em tracking, centred in (x, y, w, h), at {@code size} x the font's 9 px (shrunk
     * to fit {@code w} if it must). Drawn letter by letter at fractional positions through the pose.
     */
    public static void jost(GuiGraphicsExtractor g, String text, double x, double y, double w, double h, double size, int color) {
        if (text.isEmpty()) return;
        Font font = Minecraft.getInstance().font;
        Component[] glyphs = new Component[text.length()];
        double[] adv = new double[text.length()];
        double track = 9 * 0.26, total = 0;
        for (int i = 0; i < glyphs.length; i++) {
            glyphs[i] = Component.literal(String.valueOf(text.charAt(i))).withStyle(JOST_STYLE);
            adv[i] = font.width(glyphs[i]);
            total += adv[i] + (i < glyphs.length - 1 ? track : 0);
        }
        double k = size;
        if (total * k > w) k = w / total;
        double tx = x + (w - total * k) / 2, ty = y + (h - 9 * k) / 2;

        var pose = g.pose();
        pose.pushMatrix();
        pose.translate((float) tx, (float) ty);
        pose.scale((float) k, (float) k);
        double cx = 0;
        for (int i = 0; i < glyphs.length; i++) {
            pose.pushMatrix();
            pose.translate((float) cx, 0);
            g.text(font, glyphs[i], 0, 0, color, false);
            pose.popMatrix();
            cx += adv[i] + track;
        }
        pose.popMatrix();
    }

    /** {@link #jost}'s width of {@code text} at size 1 (tracking included), GUI px. */
    public static double jostWidth(String text) {
        Font font = Minecraft.getInstance().font;
        double track = 9 * 0.26, total = 0;
        for (int i = 0; i < text.length(); i++) {
            total += font.width(Component.literal(String.valueOf(text.charAt(i))).withStyle(JOST_STYLE));
            if (i < text.length() - 1) total += track;
        }
        return total;
    }

    /** A widget's label (button / slider / tab) in Jost capitals, white (grey when off), riding its hover lift. */
    public static void label(GuiGraphicsExtractor g, AbstractWidget w, Component message, int margin) {
        double a = w.getAlpha();
        int ink = 255;
        if (w.isActive() && w instanceof net.minecraft.client.gui.components.AbstractButton && Math.abs(w.getWidth() - w.getHeight()) >= 1)
            ink = (int) Math.round(255 * (1 - hoverEase(w))); // (a pill's label goes black as it whites out on hover, user 12-03)
        int col = ARGB.color((int) Math.round(255 * a * (w.isActive() ? 1 : 0.5)), ink, ink, ink);
        double h = w.getHeight();
        // One size for every label (0.8 of the font at the standard 20 px pill), room of half the pill's height at each
        // end so the letters stay clear of the round ends; only a label that still does not fit is shrunk.
        double pad = Math.max(margin + 2, h * 0.5);
        // (a SLIDER's label clear of its knob at either end -- 2026-12-02, the 25% smaller options: "JUKEBOX/NOTE BLOCKS: 100%" ran under it)
        if (w instanceof net.minecraft.client.gui.components.AbstractSliderButton) pad = Math.max(pad, h * 1.05);
        jost(g, caps(message), w.getX() + pad, w.getY() + lift(w), w.getWidth() - 2 * pad, h, 0.8 * Math.min(1.0, h / 20.0), col);
    }
}
