/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import com.mojang.blaze3d.platform.NativeImage;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.textures.FilterMode;
import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.gui.GuiThemes;
import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass;
import meteordevelopment.meteorclient.renderer.text.TextRenderer;
import meteordevelopment.meteorclient.utils.Utils;
import meteordevelopment.meteorclient.utils.render.color.Color;
import net.minecraft.SharedConstants;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.PlainTextButton;
import net.minecraft.client.gui.components.SpriteIconButton;
import net.minecraft.client.gui.components.events.GuiEventListener;
import net.minecraft.client.gui.screens.TitleScreen;
import net.minecraft.client.renderer.texture.DynamicTexture;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.resources.Identifier;
import net.minecraft.util.ARGB;

import java.util.Map;
import java.util.WeakHashMap;

/**
 * BitClient's title screen in voxelbit's clothes, drawn over the vanilla panorama after the vanilla GUI
 * (GuiRendererMixin calls {@link #render}; TitleScreenMixin lays the buttons out):
 *   - the Minecraft logo + splash give way to "bitclient" in voxelbit's own pixel wordmark (bit + client in the mango's green + orange) with a
 *     short LED bar under it;
 *   - every text button is an ICON CIRCLE in one row under the mango (since 2026-12-03; pills before): voxelbit's dark
 *     glass (rgb 1,1,2 at 0.80), a soft shadow and the LED comet round its rim, the LED's colours flowing across it on
 *     hover, a white Lucide icon on top and its name in Jost capitals under it while hovered (see ICON CIRCLES below);
 *   - the icon buttons (friends, language, accessibility) are round glass with their vanilla icon on top ({@link #disc});
 *   - version + copyright in small grey Jost along the bottom.
 * The vanilla widgets keep everything else -- hover, focus, clicks, sounds, tooltips, the fade-in.
 */
public final class VoxelbitTitleScreen {
    private static final GuiRenderer RENDERER = new GuiRenderer();

    /** Pill height (GUI px) and the label's line height as a fraction of it -- the same for every pill. */
    public static final int PILL_H = 15;
    private static final double LABEL = 0.50;
    /** The tagline's line height under the wordmark (GUI px) -- a step under the pills' labels (PILL_H x LABEL = 7.5). */
    private static final double TAGLINE_PX = 6.0;
    /** ...and its gap under the wordmark's foot (GUI px). */
    private static final double TAGLINE_GAP = 3.0;

    /** voxelbit's glass: rgb (1,1,2)/255. */
    private static final Color GLASS = new Color(1, 1, 2, 204);
    private static final Color WHITE = new Color(255, 255, 255, 255);
    private static final Color GREY = new Color(200, 205, 215, 255);
    private static final Color tmp = new Color();

    /** Per-button hover ease (0..1). */
    private static final Map<AbstractWidget, double[]> HOVER = new WeakHashMap<>();
    private static long lastNanos;

    private VoxelbitTitleScreen() {}

    // ---------------------------------------------------------------------------------------------------------------
    // The pixel wordmark: voxelbit's #vb-logo letters (website index.html, = game/3x3-pixel.otf's lower case: small
    // letters 4 cells tall, b / i / l / t rise one more, one empty cell between letters), spelling "bitclient"
    // (12-02: voxelbit for a while, then back), in the logo's own colours -- "bit" the mango's green, "client" its orange (red + lime until 12-03), each
    // cell's shade = row + column within its letter (light top left, darker down and right). (The LED's flowing colours
    // were tried 12-02 and put back: "change it back to red and green".)

    /** One cell's side, GUI px. */
    private static final double MARK_CELL = 3.2;
    // (built on first use, not in a static initialiser, so the class can be hot-swapped into a running game)
    private static int[] markCells;
    private static int markCols;
    /** The cells' bounds, in cells: columns markC0..markC1, rows markR0..markR1 (the word is 0..4). */
    private static int markC0, markC1, markR0, markR1;
    private static float[] markShadow;
    private static int markShadowW, markShadowH;
    /** Each cell's letter (0..8), and per letter its own blurred shadow -- the letters SWAY one by one (user 12-03). */
    private static int[] markLetter;
    private static int markLetters;
    private static float[][] markLetterShadow;
    private static int[][] markLetterShadowBox; // {c0, r0, w, h, pad}
    /** Bump when the word changes: a live swap keeps the old cached cells, this throws them away. */
    private static final int MARK_VERSION = 12;
    private static int markBuilt;

    /** Cells as {column, row, rgb} triples -- the shade = row + column in its letter, 0 (top left) .. 7. */
    private static int[] markCells() {
        if (markCells != null && markBuilt == MARK_VERSION) return markCells;
        markShadow = null;
        // (locals, not static fields: a field added by a live swap is never initialised)
        // THE MANGO'S COLOURS (user 2026-12-03: "find the mangos colors and use those" + "make bit the green and make client
        // the orange"), off voxelbit's mango (source/wip/culinary/mango.vox -- the loading screen's mango), light to dark:
        //   green  = the leaf ramp in its palette (213 c6c869, 214 bcc76a, 215 b2c76b, 200 a8c66c), then three steps down to
        //            its darkest green (210 88ac40)
        //   orange = the eight oranges the fruit is made of (88, 226..231, 240)
        // (Was "bit" red / "client" lime until 12-03; an orange turned from the red ramp was tried and was "off".)
        final int[] mangoGreen = {0xc6c869, 0xbcc76a, 0xb2c76b, 0xa8c66c, 0xa0c061, 0x98b956, 0x90b34b, 0x88ac40};
        final int[] mangoOrange = {0xfcab3e, 0xf8a13c, 0xf5963b, 0xf18c39, 0xed8138, 0xe97736, 0xe66c35, 0xe26233};
        // rows 0..4 of each letter ('#' = a cell; row 4 sits on the baseline)
        // "bitclient" (user 2026-12-02: "change the voxelbit titles to bitclient again. keep bit red and client green");
        // c + n read off game/3x3-pixel.otf
        final String[][] glyphs = {
            {"#...", "###.", "#..#", "#..#", "###."},   // b
            {"#", ".", "#", "#", "#"},                  // i
            {".#.", "###", ".#.", ".#.", "..#"},        // t
            {"....", ".###", "#...", "#...", ".###"},   // c
            {"#", "#", "#", "#", "#"},                  // l
            {"#", ".", "#", "#", "#"},                  // i
            {"....", ".###", "####", "#...", ".###"},   // e
            {"....", ".##.", "#..#", "#..#", "#..#"},   // n
            {".#.", "###", ".#.", ".#.", "..#"},        // t
        };
        final int greenLetters = 3; // "bit" green, "client" orange
        java.util.ArrayList<int[]> cells = new java.util.ArrayList<>();
        int col0 = 0;
        for (int l = 0; l < glyphs.length; l++) {
            String[] g = glyphs[l];
            for (int r = 0; r < 5; r++)
                for (int c = 0; c < g[r].length(); c++)
                    if (g[r].charAt(c) == '#') cells.add(new int[] {col0 + c, r, (l < greenLetters ? mangoGreen : mangoOrange)[Math.min(7, r + c)], l});
            col0 += g[0].length() + 1;
        }
        int wordCols = col0 - 1;

        int[] out = new int[cells.size() * 3];
        for (int i = 0; i < cells.size(); i++) System.arraycopy(cells.get(i), 0, out, i * 3, 3);
        markLetter = new int[cells.size()];
        for (int i = 0; i < cells.size(); i++) markLetter[i] = cells.get(i)[3];
        markLetters = glyphs.length;
        markLetterShadow = null;
        markC0 = markR0 = Integer.MAX_VALUE;
        markC1 = markR1 = Integer.MIN_VALUE;
        for (int[] q : cells) {
            markC0 = Math.min(markC0, q[0]); markC1 = Math.max(markC1, q[0]);
            markR0 = Math.min(markR0, q[1]); markR1 = Math.max(markR1, q[1]);
        }
        markCols = wordCols;
        markCells = out;
        markBuilt = MARK_VERSION;
        return out;
    }

    /** Samples per cell, and the blur (cells) of the wordmark's shadow. */
    private static final int SHADOW_PER_CELL = 4;
    private static final double SHADOW_SIGMA = 0.5;

    /**
     * The wordmark at (x, y) = its top-left (row 0), with voxelbit's smooth drop shadow under it: the cells' coverage
     * Gaussian-blurred (sigma half a cell), drawn as one vertex grid whose alphas carry it, so it has no steps; rgb
     * (30,32,40) at up to 0.40, a little down and right (app_gui.cpp's title wordmark).
     */
    private static void pixelMark(VoxelbitGlass.Sink s, int[] cells, double x, double y, double cell, double alpha) {
        // THE LETTERS SWAY IN PLACE (user 2026-12-03: "have the individual letters have motion sway. have the letters move
        // in place"): each letter leans on its own foot like a stem in the wind -- a few degrees either way -- and bobs a
        // touch, the phase stepping letter to letter so a slow wave runs along the word. Its cells and its own shadow turn
        // with it (one transform per letter, shared corners: no gaps).
        int per = SHADOW_PER_CELL;
        int pad = (int) Math.ceil(3 * SHADOW_SIGMA * per) + 1;
        int n = cells.length / 3;
        if (markLetterShadow == null) buildLetterShadows(cells, per, pad);
        double time = System.nanoTime() / 1e9;

        for (int l = 0; l < markLetters; l++) {
            int[] box = markLetterShadowBox[l];
            if (box == null) continue;
            // the letter's pivot: the middle of its foot (the baseline, row 5's top)
            double pivX = x + (box[0] + (box[2] - 2 * pad - 1) / (2.0 * per)) * cell, pivY = y + 5 * cell;
            // (A BOUNCY hop was tried 12-03 and put back: "go back to the shaky letters".)
            double ang = Math.toRadians(4.0) * Math.sin(time * 2 * Math.PI / 2.8 - l * 0.55)
                + Math.toRadians(1.2) * Math.sin(time * 2 * Math.PI / 1.3 - l * 1.1); // (a slow lean + a small flutter)
            double bob = 0.10 * cell * Math.sin(time * 2 * Math.PI / 2.1 - l * 0.8);
            double cs = Math.cos(ang), sn = Math.sin(ang);

            // shadow: sample (i, j) at the centre of its sub-cell; offset as voxelbit's (0.18 cell right, 0.25 down), turned with the letter
            float[] sh = markLetterShadow[l];
            int w = box[2], h = box[3];
            double step = cell / per, ox = x + box[0] * cell - (pad - 0.5) * step + 0.18 * cell;
            double oy = y + box[1] * cell - (pad - 0.5) * step + 0.25 * cell;
            s.reserve(w * h, (w - 1) * (h - 1) * 6);
            int[] idx = new int[w * h];
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) {
                    tmp.set(30, 32, 40, (int) Math.round(Math.min(1, sh[j * w + i] * 0.40 * alpha) * 255));
                    double dx = ox + i * step - pivX, dy = oy + j * step - pivY;
                    idx[j * w + i] = s.vert(pivX + dx * cs - dy * sn, pivY + dx * sn + dy * cs + bob, tmp);
                }
            for (int j = 0; j + 1 < h; j++)
                for (int i = 0; i + 1 < w; i++) {
                    if (sh[j * w + i] + sh[j * w + i + 1] + sh[(j + 1) * w + i] + sh[(j + 1) * w + i + 1] < 0.004f) continue;
                    s.quad(idx[j * w + i], idx[(j + 1) * w + i], idx[(j + 1) * w + i + 1], idx[j * w + i + 1]); // (TL, BL, BR, TR)
                }

            // cells, each its own shade
            int a8 = (int) Math.round(255 * alpha);
            for (int c = 0; c < n; c++) {
                if (markLetter[c] != l) continue;
                int i = c * 3, rgb = cells[i + 2];
                tmp.set((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a8);
                double cx = x + cells[i] * cell - pivX, cy = y + cells[i + 1] * cell - pivY;
                s.reserve(4, 6);
                int tl = s.vert(pivX + cx * cs - cy * sn, pivY + cx * sn + cy * cs + bob, tmp);
                int bl = s.vert(pivX + cx * cs - (cy + cell) * sn, pivY + cx * sn + (cy + cell) * cs + bob, tmp);
                int br = s.vert(pivX + (cx + cell) * cs - (cy + cell) * sn, pivY + (cx + cell) * sn + (cy + cell) * cs + bob, tmp);
                int tr = s.vert(pivX + (cx + cell) * cs - cy * sn, pivY + (cx + cell) * sn + cy * cs + bob, tmp);
                s.quad(tl, bl, br, tr);
            }
        }
    }

    /** Each letter's coverage, Gaussian-blurred (sigma half a cell) -- its own drop shadow, so it can turn with it. */
    private static void buildLetterShadows(int[] cells, int per, int pad) {
        int n = cells.length / 3;
        float[][] out = new float[markLetters][];
        int[][] boxes = new int[markLetters][];
        double sig = SHADOW_SIGMA * per;
        int rad = (int) Math.ceil(3 * sig);
        double[] ker = new double[2 * rad + 1];
        double sum = 0;
        for (int i = -rad; i <= rad; i++) sum += ker[i + rad] = Math.exp(-0.5 * i * i / (sig * sig));
        for (int i = 0; i < ker.length; i++) ker[i] /= sum;
        for (int l = 0; l < markLetters; l++) {
            int c0 = Integer.MAX_VALUE, c1 = Integer.MIN_VALUE, r0 = Integer.MAX_VALUE, r1 = Integer.MIN_VALUE;
            for (int c = 0; c < n; c++) if (markLetter[c] == l) {
                c0 = Math.min(c0, cells[c * 3]); c1 = Math.max(c1, cells[c * 3]);
                r0 = Math.min(r0, cells[c * 3 + 1]); r1 = Math.max(r1, cells[c * 3 + 1]);
            }
            if (c0 == Integer.MAX_VALUE) continue;
            int w = (c1 - c0 + 1) * per + 2 * pad + 1, h = (r1 - r0 + 1) * per + 2 * pad + 1;
            float[] cov = new float[w * h];
            for (int c = 0; c < n; c++) if (markLetter[c] == l) {
                int cx = pad + (cells[c * 3] - c0) * per, cy = pad + (cells[c * 3 + 1] - r0) * per;
                for (int j = 0; j < per; j++) for (int k = 0; k < per; k++) cov[(cy + j) * w + cx + k] = 1;
            }
            float[] rowPass = new float[w * h];
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) {
                    double a = 0;
                    for (int k = -rad; k <= rad; k++) { int ii = i + k; if (ii >= 0 && ii < w) a += ker[k + rad] * cov[j * w + ii]; }
                    rowPass[j * w + i] = (float) a;
                }
            float[] blur = new float[w * h];
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) {
                    double a = 0;
                    for (int k = -rad; k <= rad; k++) { int jj = j + k; if (jj >= 0 && jj < h) a += ker[k + rad] * rowPass[jj * w + i]; }
                    blur[j * w + i] = (float) a;
                }
            out[l] = blur;
            boxes[l] = new int[] {c0, r0, w, h, pad};
        }
        markLetterShadowBox = boxes;
        markLetterShadow = out;
    }

    /** True for a button of the title screen now showing -- its vanilla look is replaced (VoxelbitTitleButtonMixin). */
    public static boolean owns(AbstractButton button) {
        Minecraft mc = Minecraft.getInstance();
        if (!(mc.gui.screen() instanceof TitleScreen title)) return false;
        for (GuiEventListener child : title.children()) if (child == button) return true;
        return false;
    }

    /** The label as shown: the vanilla text without a trailing "..." (OPTIONS, not OPTIONS...). */
    public static String label(AbstractButton b) {
        String s = b.getMessage().getString().strip();
        while (s.endsWith(".") || s.endsWith("…")) s = s.substring(0, s.length() - 1);
        return s;
    }

    /** The button's translation key ("menu.singleplayer"...), or "" for a literal label. */
    public static String key(AbstractButton b) {
        return b.getMessage().getContents() instanceof TranslatableContents t ? t.getKey() : "";
    }

    /** Width (GUI px) for a column of pills: the widest label at the pill's text size, plus room either side. */
    public static int fitWidth(Iterable<? extends AbstractButton> buttons, int pillH) {
        try {
            double gs = Minecraft.getInstance().getWindow().getGuiScale();
            TextRenderer text = TextRenderer.get();
            text.begin(null, 1, true, false); // (measure only)
            double unitH = text.getHeight();
            text.end();
            text.begin(null, (pillH * gs * LABEL) / unitH, true, false);
            double widest = 0;
            for (AbstractButton b : buttons) widest = Math.max(widest, text.getWidth(label(b)));
            text.end();
            return (int) Math.ceil(widest / gs + pillH * 1.6);
        } catch (Throwable t) {
            return 150;
        }
    }

    /**
     * An icon button's round glass, drawn into the vanilla GUI stream in place of its stone background, so the icon
     * (drawn right after by vanilla) sits on it: one fill per screen-pixel row -- voxelbit's glass, 45% at the top easing
     * to full by 60% down -- the round edge feathered by a part-alpha pixel each side.
     */
    public static void disc(GuiGraphicsExtractor graphics, AbstractButton b) {
        Minecraft mc = Minecraft.getInstance();
        if (mc.gui.overlay() != null) return;
        float gs = (float) mc.getWindow().getGuiScale();
        double a = b.getAlpha();
        if (a <= 0.01) return;
        double[] hv = HOVER.get(b);
        double hov = hv == null ? 0 : hv[0];
        double body = (b.isActive() ? 0.80 + 0.15 * hov : 0.55) * a;

        int d = Math.round(Math.min(b.getWidth(), b.getHeight()) * gs);
        int x0 = Math.round((b.getX() + b.getWidth() / 2f) * gs) - d / 2;
        int y0 = Math.round((b.getY() + b.getHeight() / 2f) * gs) - d / 2;
        double r = d / 2.0;

        graphics.pose().pushMatrix();
        graphics.pose().scale(1f / gs, 1f / gs);
        for (int py = 0; py < d; py++) {
            double yc = py + 0.5 - r;
            double half = Math.sqrt(Math.max(0, r * r - yc * yc));
            if (half <= 0) continue;
            double t = Math.min(1, (py + 0.5) / (d * 0.6));
            t = t * t * (3 - 2 * t);
            int alpha = (int) Math.round(255 * body * (0.45 + 0.55 * t));
            int whole = (int) Math.floor(half);
            int l = x0 + (int) Math.round(r) - whole, rr = x0 + (int) Math.round(r) + whole;
            int y = y0 + py;
            if (rr > l) graphics.fill(l, y, rr, y + 1, ARGB.color(alpha, 1, 1, 2));
            int edge = (int) Math.round(alpha * (half - whole));
            if (edge > 0) {
                graphics.fill(l - 1, y, l, y + 1, ARGB.color(edge, 1, 1, 2));
                graphics.fill(rr, y, rr + 1, y + 1, ARGB.color(edge, 1, 1, 2));
            }
        }
        graphics.pose().popMatrix();
    }

    /** Per-button state: [0] hover ease, [1] lift ease, [2] lift this frame (screen px, negative = up). */
    private static double[] hover(AbstractButton b) {
        double[] hv = HOVER.get(b);
        if (hv == null || hv.length < 3) {
            double[] n = new double[3];
            if (hv != null) System.arraycopy(hv, 0, n, 0, hv.length);
            HOVER.put(b, n);
            hv = n;
        }
        return hv;
    }

    /**
     * voxelbit's hover lift (ui/app_gui.cpp yHoverLift -- the top pills', on every control): up 0.24 of a UI unit toward
     * you, eased in and out over ~0.08 s, smoothstepped; not while pressed. Here a UI unit = half a pill. Returns (and
     * keeps in hv[2] for the text pass) the y offset in screen px.
     */
    private static double lift(AbstractButton b, double[] hv, boolean hovered, double dt, double gs) {
        boolean pressed = hovered && Minecraft.getInstance().mouseHandler.isLeftPressed();
        double target = hovered && !pressed ? 1 : 0;
        hv[1] += (target - hv[1]) * (1 - Math.exp(-dt / 0.08));
        double s = hv[1] * hv[1] * (3 - 2 * hv[1]);
        hv[2] = -(PILL_H * gs * 0.5) * 0.24 * s;
        return hv[2];
    }

    /** True if the buttons are not (yet) in the BitClient layout: not circles yet, or an icon button still shown. */
    private static boolean needsLayout(TitleScreen title) {
        for (GuiEventListener child : title.children()) {
            if (child instanceof SpriteIconButton icon) { if (icon.visible) return true; }
            else if (child instanceof PlainTextButton) continue;
            else if (child instanceof AbstractButton b && (b.getHeight() != CIRCLE_D || b.getWidth() != CIRCLE_D)) return true;
        }
        return false;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // ICON CIRCLES (user 2026-12-03: "on the bitclient main menu, change the pills to icon circles instead, below the
    // mango. fetch modern icons"): SINGLEPLAYER / MULTIPLAYER / OPTIONS / QUIT GAME as one centred ROW of glass circles
    // under the spinning mango, each with a LUCIDE icon (lucide.dev, ISC licence -- assets/bitclient/textures/gui/title/
    // LUCIDE-LICENSE.txt): user, users, settings, power, rasterised white at 128 px. The name fades in under a circle
    // while it is hovered. Drawn by VoxelbitUi.circleButton from VoxelbitTitleButtonMixin.

    /** Circle diameter, gap between circles (GUI px), the icon's share of the diameter. (22 / 10 at first; user, same
     *  day: "make the buttons 25% smaller" -> 16 / 7.) */
    public static final int CIRCLE_D = 16;
    private static final int CIRCLE_GAP = 7;
    /** The hovered circle's name: line height (GUI px) and gap under the circle. */
    private static final double NAME_PX = 5.5, NAME_GAP = 3;
    /** The wordmark + tagline this far (GUI px) above where the pill column hung them. */
    private static final double WORD_LIFT = 10;
    private static final double ICON_FRAC = 0.50;
    private static final int ICON_PX = 128;
    /**
     * The mango's foot, its shadow included, in the background frame's rows (MangoBackground's 2048 x 1152 frames, cover-
     * fitted): the loop's crops end at row 752.
     */
    private static final double MANGO_FOOT_ROW = 760;
    /** The circles' top this far (GUI px) under the mango's foot. */
    private static final double UNDER_MANGO = 8;

    /** Translation key -> icon file (textures/gui/title/NAME.png); a button not listed shows no icon (its name on hover). */
    private static String iconName(AbstractButton b) {
        return switch (key(b)) {
            case "menu.singleplayer" -> "singleplayer";
            case "menu.multiplayer" -> "multiplayer";
            case "menu.options" -> "options";
            case "menu.quit" -> "quit";
            default -> null;
        };
    }

    /** Icon textures by "name@px": each made at exactly the size it is drawn, so it lands 1:1 on screen pixels. */
    private static final Map<String, Identifier> ICONS = new java.util.HashMap<>();
    /** The 128 px icons' alpha, read once. */
    private static Map<String, float[]> ICON_ALPHA; // (made on first use: a static ADDED by a live swap is never initialised)

    /**
     * The icon at {@code px} screen pixels: the 128 px PNG's coverage box-filtered (area-averaged) down to px x px, white,
     * straight alpha. (Drawn as 128 px and shrunk by the GPU, its edges came out speckled -- user 2026-12-03: "fix the
     * noise around the text and icon".)
     */
    private static Identifier icon(String name, int px) {
        String key = name + "@" + px;
        if (ICONS.containsKey(key)) return ICONS.get(key);
        Identifier id = null;
        try {
            if (ICON_ALPHA == null) ICON_ALPHA = new java.util.HashMap<>();
            float[] src = ICON_ALPHA.get(name);
            if (src == null) {
                var res = Minecraft.getInstance().getResourceManager().getResource(MeteorClient.identifier("textures/gui/title/" + name + ".png"));
                if (res.isPresent()) {
                    try (var in = res.get().open(); NativeImage img = NativeImage.read(in)) {
                        src = new float[ICON_PX * ICON_PX];
                        for (int y = 0; y < ICON_PX; y++)
                            for (int x = 0; x < ICON_PX; x++) src[y * ICON_PX + x] = ((img.getPixel(x, y) >>> 24) & 255) / 255f;
                    }
                    ICON_ALPHA.put(name, src);
                }
            }
            if (src != null) {
                float[] dst = boxResample(src, ICON_PX, px);
                NativeImage out = new NativeImage(px, px, false);
                for (int y = 0; y < px; y++)
                    for (int x = 0; x < px; x++) out.setPixel(x, y, (Math.round(dst[y * px + x] * 255) << 24) | 0xFFFFFF);
                id = MeteorClient.identifier("title_icon/" + name + "_" + px);
                Minecraft.getInstance().getTextureManager().register(id, new IconTexture(name, out));
            }
        } catch (Throwable t) {
            MeteorClient.LOG.warn("BitClient: title icon {} at {} px failed", name, px, t);
        }
        ICONS.put(key, id);
        return id;
    }

    /** n x n -> m x m area average (each destination pixel = the mean of the source area it covers, partial texels weighted). */
    private static float[] boxResample(float[] src, int n, int m) {
        double k = (double) n / m;
        float[] tmpRows = new float[n * m];
        for (int y = 0; y < n; y++)
            for (int x = 0; x < m; x++) tmpRows[y * m + x] = (float) span(src, y * n, 1, n, x * k, (x + 1) * k);
        float[] out = new float[m * m];
        for (int y = 0; y < m; y++)
            for (int x = 0; x < m; x++) out[y * m + x] = (float) span(tmpRows, x, m, n, y * k, (y + 1) * k);
        return out;
    }

    /** Mean of v[base + i*stride] over the continuous range [a, b) of i. */
    private static double span(float[] v, int base, int stride, int n, double a, double b) {
        double sum = 0;
        for (int i = (int) Math.floor(a); i < Math.min(n, Math.ceil(b)); i++) {
            double w = Math.min(b, i + 1) - Math.max(a, i);
            if (w > 0) sum += w * v[base + i * stride];
        }
        return sum / (b - a);
    }

    /** DynamicTexture with smooth (linear, clamped) sampling. */
    private static final class IconTexture extends DynamicTexture {
        IconTexture(String name, NativeImage img) {
            super(() -> "BitClient title icon " + name, img);
            this.sampler = RenderSystem.getSamplerCache().getClampToEdge(FilterMode.LINEAR);
        }
    }

    /** One title button as an icon circle (VoxelbitTitleButtonMixin, in the vanilla stream). */
    public static void circle(GuiGraphicsExtractor graphics, AbstractButton b) {
        if (Minecraft.getInstance().gui.overlay() != null) return;
        if (b instanceof PlainTextButton) return; // (the copyright line: drawn as text in render(), never a circle)
        String name = iconName(b);
        VoxelbitUi.circleButton(graphics, b, name == null ? null : px -> icon(name, px), ICON_FRAC);
    }

    /** Where the pill column used to start (GUI px) -- the wordmark and tagline stay hung from it. */
    private static double wordAnchor(TitleScreen title) {
        return Math.max(70, (title.height - 4 * (PILL_H + 3)) / 2 + 30);
    }

    /**
     * The layout (TitleScreenMixin runs it after init; render re-runs it if it finds the buttons out of it): the text
     * buttons ONE CENTRED ROW of CIRCLE_D circles (left to right in their vanilla order: singleplayer, multiplayer,
     * options, quit), the row's top UNDER_MANGO under the mango's foot as the background is cover-fitted (kept on screen
     * with room for the hover name and the footer); the icon buttons (friends, language, accessibility) hidden and
     * switched off (user 2026-12-02: "remove the friends button, language button, and accessibility settings" -- the
     * mixin also removes them outright). (Until 2026-12-03 a column of pills, PILL_H tall, as wide as the widest label.)
     */
    public static void layout(TitleScreen title) {
        java.util.List<AbstractButton> row = new java.util.ArrayList<>();
        for (GuiEventListener child : title.children()) {
            if (child instanceof SpriteIconButton icon) {
                icon.visible = false;
                icon.active = false;
            } else if (child instanceof PlainTextButton) {
                continue;
            } else if (child instanceof AbstractButton b && !"menu.online".equals(key(b))) {
                row.add(b);
            }
        }
        row.sort(java.util.Comparator.comparingInt(AbstractButton::getY).thenComparingInt(AbstractButton::getX));

        double s = Math.max(title.width / (double) MangoBackground.WIDTH, title.height / (double) MangoBackground.HEIGHT);
        double foot = (title.height - MangoBackground.HEIGHT * s) / 2 + MANGO_FOOT_ROW * s;
        int y = (int) Math.round(Math.min(foot + UNDER_MANGO, title.height - CIRCLE_D - 28));
        int rowW = row.size() * CIRCLE_D + Math.max(0, row.size() - 1) * CIRCLE_GAP;
        int x = title.width / 2 - rowW / 2;
        for (AbstractButton b : row) {
            b.setWidth(CIRCLE_D);
            b.setHeight(CIRCLE_D);
            b.setPosition(x, y);
            x += CIRCLE_D + CIRCLE_GAP;
        }
    }

    public static void render(TitleScreen title, GuiGraphicsExtractor graphics, int mouseX, int mouseY) {
        Minecraft mc = Minecraft.getInstance();
        // (not over the loading screen while it fades out -- the widgets fade in after it anyway)
        if (mc.gui.overlay() != null) return;
        TextRenderer text = TextRenderer.get();
        double gs = mc.getWindow().getGuiScale();
        double sw = mc.getWindow().getWidth(), sh = mc.getWindow().getHeight();

        long now = System.nanoTime();
        double dt = lastNanos == 0 ? 0 : Math.min(0.1, (now - lastNanos) / 1e9);
        lastNanos = now;

        if (needsLayout(title)) layout(title);

        // The widgets' fade (vanilla fades them in after the loading screen) -- the wordmark and footer follow it.
        float fade = 1;
        for (GuiEventListener child : title.children()) {
            if (child instanceof AbstractButton b) { fade = b.getAlpha(); break; }
        }

        Utils.unscaledProjection();
        RENDERER.theme = GuiThemes.get();
        RENDERER.begin(graphics);

        // (The buttons -- icon circles since 2026-12-03 -- are drawn in the vanilla stream: circle(), from
        //  VoxelbitTitleButtonMixin. The wordmark + tagline stay hung from where the pill column used to start.)
        // (WORD_LIFT: user 2026-12-03 "move the bitclient and designed for ... text up a little")
        double topY = (wordAnchor(title) - WORD_LIFT) * gs;

        // ---- The wordmark's LED bar
        double markH = 24 * gs;                                // the capitals' line height, in screen px
        double markY = Math.max(10 * gs, (topY != Double.MAX_VALUE ? topY : sh * 0.4) - 62 * gs);
        double barW = 46 * gs, barH = Math.max(3, 2.2 * gs);
        // Centred in the gap between the capitals' baseline (Jost's caps end ~0.73 of the line down, measured off the
        // 12-02 shot) and the first pill's top (user 2026-12-02: "move that led bar in the middle between the bitclient
        // text and the pills").
        double capsBottom = markY + markH * 0.73;
        double pillTop = topY != Double.MAX_VALUE ? topY : markY + 62 * gs;
        markCells(); // (its bounds: the bar sits midway between the mark's foot and the pills; a pixel ring round the word was tried and removed 12-02)
        double markFoot = capsBottom + (markR1 - 4) * MARK_CELL * gs;
        double barY = (markFoot + pillTop) / 2 - barH / 2;
        // (THE BAR ITSELF IS GONE -- user 2026-12-02: "remove the rainbow bar on the bitclient home screen"; its place, the
        //  middle of the gap, now holds the tagline -- see TAGLINE below)
        // (CLOSER UNDER THE WORD -- user 2026-12-02: "move the designed for anarchy text closer to bitclient": a fixed small
        //  gap under the mark's foot, no longer the middle of the gap down to the pills)
        // (...BACK OUT HALF THE WAY -- user, same evening: "way to close move it back out but half the distance": halfway
        //  between that close spot and the old one, the middle of the gap down to the pills)
        double taglineMidY = ((markFoot + TAGLINE_GAP * gs + TAGLINE_PX * gs / 2) + (barY + barH / 2)) / 2;

        // ---- "bitclient" in voxelbit's pixel wordmark (user 2026-12-02: "make the bitclient font the same as the
        // voxelbit font. make the bit red and the client green"), feet on the line the Jost capitals stood on
        if (fade > 0.01) {
            double cell = MARK_CELL * gs;
            int[] m = markCells();
            pixelMark(VoxelbitGlass.sink(RENDERER), m, sw / 2 - markCols * cell / 2, capsBottom - 5 * cell, cell, fade);
        }

        RENDERER.end();

        // ---- Text: labels, wordmark, footer (Jost; Font draws capitals with voxelbit's tracking)
        text.begin(graphics, 1, true, false); // (measure only -- nothing drawn)
        double unitH = text.getHeight();
        text.end();

        for (GuiEventListener child : title.children()) {
            if (!(child instanceof AbstractButton b) || !b.visible || b instanceof SpriteIconButton) continue;
            double a = b.getAlpha();
            if (a <= 0.01) continue;

            if (b instanceof PlainTextButton) {
                // The copyright line: small grey, white under the cursor.
                // (its "!" dropped -- user 2026-12-02: "remove the ! at the end of this")
                String label = b.getMessage().getString().replaceAll("!+\\s*$", "");
                text.begin(graphics, (9 * gs * 0.62) / unitH);
                tmp.set(b.isHoveredOrFocused() ? WHITE : GREY);
                tmp.a = (int) (tmp.a * a * (b.isHoveredOrFocused() ? 1 : 0.75));
                double tw = text.getWidth(label);
                text.render(label, sw - tw - 6 * gs, sh - text.getHeight() - 4 * gs, tmp, true);
                text.end();
            }
        }

        // The hovered circle's NAME under it (Meteor's smooth text, as the tagline -- Minecraft's own font at this size was
        // jagged: "fix the noise around the text"); it fades with the circle's hover and stays put while the circle lifts.
        for (GuiEventListener child : title.children()) {
            if (!(child instanceof AbstractButton b) || !b.visible || b instanceof SpriteIconButton || b instanceof PlainTextButton) continue;
            double ease = VoxelbitUi.hoverEase(b) * b.getAlpha();
            if (ease <= 0.01) continue;
            String name = label(b).toUpperCase(java.util.Locale.ROOT);
            text.begin(graphics, (NAME_PX * gs) / unitH);
            double tw = text.getWidth(name);
            tmp.set(WHITE);
            tmp.a = (int) Math.round(255 * 0.92 * ease);
            text.render(name, (b.getX() + b.getWidth() / 2.0) * gs - tw / 2, (b.getY() + b.getHeight() + NAME_GAP) * gs, tmp, true);
            text.end();
        }

        if (fade > 0.01) {
            // TAGLINE under the wordmark (user 2026-12-02: "under neath bitclient title I want you to put the text DESIGNED
            // FOR ANARCHY text. modern text caps"): Jost capitals with voxelbit's tracking (Font), white a little soft,
            // centred where the LED bar was -- midway between the mark's foot and the first pill
            String tagline = "DESIGNED FOR REDSTONE"; // (was "DESIGNED FOR ANARCHY" -- user 2026-12-03: "instead of anarchy, say designed for redstone")
            text.begin(graphics, (TAGLINE_PX * gs) / unitH);
            double tw = text.getWidth(tagline);
            tmp.set(WHITE);
            tmp.a = (int) (255 * 0.88 * fade);
            text.render(tagline, sw / 2 - tw / 2, taglineMidY - text.getHeight() / 2, tmp, true);
            text.end();
        }

        if (fade > 0.01) {
            // Version, bottom left
            // (user 2026-12-02: "in the bottom left make it say voxelbit next to minecraft 26.3"; back to BitClient same day)
            String version = "Minecraft " + SharedConstants.getCurrentVersion().name();   // (user 2026-12-02: "remove bitclient from here")
            text.begin(graphics, (9 * gs * 0.62) / unitH);
            tmp.set(GREY);
            tmp.a = (int) (255 * 0.75 * fade);
            text.render(version, 6 * gs, sh - text.getHeight() - 4 * gs, tmp, true);
            text.end();
        }

        Utils.scaledProjection();
        VoxelbitTitleShot.onTitleFrame();
    }
}
