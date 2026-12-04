/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.AbstractSliderButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.layouts.Layout;

import java.util.Collections;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * BitClient (user 2026-12-02: "shrink the options 25%" / "the entire options ui" / "make them the same pill sizes as the
 * main menu pills"): the Options screens' pills at the game menu's size -- 3/4 as wide and tall (20 -> 15; the Jost label
 * follows the height, VoxelbitUi.label). Vanilla's two option widths stay a pair: a half pill 150 -> 112, the step to the
 * next column 160 -> 120, a full-width pill 310 -> 232 (two halves and the gap), the list's rows 25 -> 19.
 * (2026-12-03: another quarter off -- 0.5625 of vanilla -- tried and RESTORED the same evening: "restore the size of
 * the options ui".)
 */
public final class VoxelbitMenuScale {
    public static final float K = 0.75f;
    public static final int SMALL = 112, STEP = 120, BIG = 232, HALF = 116, ROW = 19;
    private static final Set<AbstractWidget> DONE = Collections.newSetFromMap(new WeakHashMap<>());

    private VoxelbitMenuScale() {}

    /** Shrinks a widget once (a widget kept across a re-layout is never shrunk twice). */
    public static void shrink(AbstractWidget w) {
        if (!DONE.add(w)) return;
        int width = w.getWidth();
        int nw = width == 310 ? BIG : width == 150 ? SMALL : Math.round(width * K);
        w.setSize(nw, Math.round(w.getHeight() * K));
    }

    /** Every pill (button, cycle button, slider) a screen's layout holds -- not lists or text. */
    public static void shrinkPills(Layout layout) {
        layout.visitWidgets(w -> {
            if (w instanceof AbstractButton || w instanceof AbstractSliderButton) shrink(w);
        });
    }
}
