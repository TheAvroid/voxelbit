/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.themes.meteor.widgets;

import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorGuiTheme;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorWidget;
import meteordevelopment.meteorclient.gui.widgets.WWidget;
import meteordevelopment.meteorclient.gui.widgets.containers.WWindow;

/**
 * BitClient, voxelbit's panel: the title is its OWN PILL floating above the card (voxelbit's tab pills sit above its
 * card, apart from it), filled with the LED's colours like voxelbit's selected tab; under it the CARD -- rounded
 * ("iPhone") corners, dark glass clearing towards the top, a soft shadow outside it and the LED comet round its edge.
 */
public class WMeteorWindow extends WWindow implements MeteorWidget {
    /** BitClient: true for the module category windows -- their rows are pills of their own, so no card behind them. */
    public boolean pillsOnly;

    /**
     * BitClient: when set, the title pill takes THIS widget's width and thickness (centred in the header) -- the B
     * builds menu, whose title matches its build pills (user 2026-12-03: "make the builds pill as thick as kfc and make
     * the builds pill shorter to match kfc").
     */
    public WWidget matchPill;

    public WMeteorWindow(WWidget icon, String title) {
        super(icon, title);
    }

    @Override
    protected WHeader header(WWidget icon) {
        return new WMeteorHeader(icon);
    }

    @Override
    protected void onRender(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
        MeteorGuiTheme theme = theme();

        // The card is the body only -- below the title pill, which floats apart from it.
        double cardY = y + header.height;
        double cardH = height - header.height;
        if (cardH < theme.scale(2) || pillsOnly) return;

        // Corners = half a module row, so the rows' pills (inset evenly) sit exactly concentric inside the card.
        double rowH = theme.scale(4) * 2 + theme.textHeight();
        double r = Math.min(rowH / 2, cardH / 2);
        // A short card (Favorites, Active with one or two rows) is even glass -- the top-clearing fade squeezed into a
        // row or two reads as a dark lip under the pill.
        double topAlpha = cardH < rowH * 3 ? 1 : 0.45;
        VoxelbitGlass.shadow(renderer, x, cardY, width, cardH, r, 10, theme.scale(1.5), 30);
        VoxelbitGlass.glass(renderer, x, cardY, width, cardH, r, theme.backgroundColor.get(), topAlpha, Math.min(cardH * 0.55, theme.scale(60)));
        // Neighbouring cards are staggered round the comet's lap by where they stand.
        VoxelbitGlass.led(renderer, x, cardY, width, cardH, r, meteordevelopment.meteorclient.utils.render.VoxelbitUi.LED_W * meteordevelopment.meteorclient.MeteorClient.mc.getWindow().getGuiScale() /* (Meteor draws in px; every LED one width, user 12-03) */, 3.0, x * 0.0006);
    }

    private class WMeteorHeader extends WHeader {
        public WMeteorHeader(WWidget icon) {
            super(icon);
        }

        @Override
        protected void onRender(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
            MeteorGuiTheme theme = theme();
            double inset = theme.scale(4); // (the bottom inset is the gap between the pill and the card)
            double h = height - inset * 2;

            WWidget m = matchPill;
            if (m != null && m.width > 0 && m.height > 0) {
                double mh = m.height, my = y + (height - mh) / 2;
                VoxelbitGlass.shadow(renderer, m.x, my, m.width, mh, mh / 2, 6, theme.scale(1), 30);
                VoxelbitGlass.ledFill(renderer, m.x, my, m.width, mh, mh / 2, 0.92, 0.5, m.x * 0.0006);
                return;
            }

            // Full width: the pill spans the card exactly (no side inset).
            VoxelbitGlass.shadow(renderer, x, y + inset, width, h, h / 2, 6, theme.scale(1), 30);
            VoxelbitGlass.ledFill(renderer, x, y + inset, width, h, h / 2, 0.92, 0.5, x * 0.0006);
        }
    }
}
