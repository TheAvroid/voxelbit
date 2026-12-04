/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.themes.meteor.widgets;

import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorGuiTheme;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorWidget;
import meteordevelopment.meteorclient.gui.utils.AlignmentX;
import meteordevelopment.meteorclient.gui.widgets.pressable.WPressable;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.meteorclient.utils.render.color.Color;
import net.minecraft.util.Mth;

import static com.mojang.blaze3d.platform.InputConstants.MOUSE_BUTTON_LEFT;
import static com.mojang.blaze3d.platform.InputConstants.MOUSE_BUTTON_RIGHT;
import static meteordevelopment.meteorclient.MeteorClient.mc;

public class WMeteorModule extends WPressable implements MeteorWidget {
    private final Module module;
    private final String title;

    private double titleWidth;

    private double animationProgress1;

    private double animationProgress2;

    /** BitClient: drawn like an idle row even when the module is on (the Active window, where every row is on). */
    public boolean plain;

    private static final Color PILL = new Color(), PILL_TOP = new Color();

    public WMeteorModule(Module module, String title) {
        this.module = module;
        this.title = title.toUpperCase(java.util.Locale.ROOT);   // BitClient: module names in CAPS (user 2026-12-03: "make caps the meteor modules")
        this.tooltip = module.description;

        if (module.isActive()) {
            animationProgress1 = 1;
            animationProgress2 = 1;
        } else {
            animationProgress1 = 0;
            animationProgress2 = 0;
        }
    }

    @Override
    public double pad() {
        return theme.scale(4);
    }

    @Override
    protected void onCalculateSize() {
        double pad = pad();

        if (titleWidth == 0) titleWidth = theme.textWidth(title);

        width = pad + titleWidth + pad;
        height = pad + theme.textHeight() + pad;
    }

    @Override
    protected void onPressed(int button) {
        if (button == MOUSE_BUTTON_LEFT) module.toggle();
        else if (button == MOUSE_BUTTON_RIGHT) mc.gui.setScreen(theme.moduleScreen(module));
    }

    @Override
    protected void onRender(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
        MeteorGuiTheme theme = theme();
        double pad = pad();

        animationProgress1 += delta * 4 * (((module.isActive() && !plain) || mouseOver) ? 1 : -1);
        animationProgress1 = Mth.clamp(animationProgress1, 0, 1);

        animationProgress2 += delta * 6 * (module.isActive() ? 1 : -1);
        animationProgress2 = Mth.clamp(animationProgress2, 0, 1);

        // BitClient: the rows sit together on the window's glass card -- hover = a faint glass pill, active = the LED
        // pill (both fade in), inset from the card.
        double ix = theme.scale(9), iy = theme.scale(2.5); // (the pill sits well inside the card's sides)
        double pw = width - ix * 2, ph = height - iy * 2;
        double lift = 0;
        if (animationProgress1 > 0) {
            Color bg = theme.moduleBackground.get();
            PILL.set(bg.r, bg.g, bg.b, (int) (bg.a * animationProgress1));
            meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.glass(renderer, x + ix, y + iy, pw, ph, ph / 2, PILL, 0.6, ph * 0.6);
        }
        if (animationProgress2 > 0 && !plain) {
            // voxelbit's selected-tab fill: the LED's colours flowing across (half the loop, not the whole rainbow).
            meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.ledFill(renderer, x + ix, y + iy, pw, ph, ph / 2, 0.9 * animationProgress2, 0.5, (x + y) * 0.0006);
        }

        double x = this.x + pad;
        double w = width - pad * 2;

        if (theme.moduleAlignment.get() == AlignmentX.Center) {
            x += w / 2 - titleWidth / 2;
        } else if (theme.moduleAlignment.get() == AlignmentX.Right) {
            x += w - titleWidth;
        }

        renderer.text(title, x, y + pad - lift, theme.textColor.get(), false);
    }

    /** BitClient: a module switched on = voxelbit's accept, off = its close at 0.75; right click (settings) = select. */
    @Override
    protected void pressSound(int button) {
        if (button != MOUSE_BUTTON_LEFT) super.pressSound(button);
        else if (module.isActive()) meteordevelopment.meteorclient.utils.render.VoxelbitSounds.play(meteordevelopment.meteorclient.utils.render.VoxelbitSounds.Cue.ACCEPT);
        else meteordevelopment.meteorclient.utils.render.VoxelbitSounds.play(meteordevelopment.meteorclient.utils.render.VoxelbitSounds.Cue.CLOSE, 0.75f);
    }
}
