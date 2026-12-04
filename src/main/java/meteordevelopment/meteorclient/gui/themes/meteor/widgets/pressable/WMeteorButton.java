/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.themes.meteor.widgets.pressable;

import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.renderer.packer.GuiTexture;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorGuiTheme;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorWidget;
import meteordevelopment.meteorclient.gui.widgets.pressable.WButton;

public class WMeteorButton extends WButton implements MeteorWidget {
    private double hovT, liftT; // (pill hover fade + lift, 0..1)
    private long lastNs;
    private meteordevelopment.meteorclient.utils.render.color.Color textInk; // (a pill's text: white -> black as it inverts on hover)

    public WMeteorButton(String text, GuiTexture texture) {
        super(text, texture);
    }

    @Override
    protected void onRender(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
        MeteorGuiTheme theme = theme();
        double pad = pad();

        double ty = y; // (the text rides with a lifted pill)
        textInk = null;
        if (pill) {
            // THE MAIN MENU PILL (VoxelbitUi.button, user 12-03 "same design language"): dark glass 0.80 -> 0.90 hovered,
            // the LED fill fading in on hover, the LED comet round it, lifting 12% of its height on hover (not while held).
            long now = System.nanoTime();
            double dt = lastNs == 0 ? 0 : Math.min(0.1, (now - lastNs) / 1e9);
            lastNs = now;
            hovT = Math.max(0, Math.min(1, hovT + dt * (mouseOver ? 7 : -5)));
            liftT += ((mouseOver && !pressed ? 1 : 0) - liftT) * (1 - Math.exp(-dt / 0.08));
            double hov = hovT * hovT * (3 - 2 * hovT), e = liftT * liftT * (3 - 2 * liftT);
            double py = y - (height * 0.5) * 0.24 * e, r = height / 2, phase = (x + y) * 0.003;
            ty = py;
            meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.shadow(renderer, x, py, width, height, r, 6, theme.scale(1), 26);
            meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.glass(renderer, x, py, width, height, r, new meteordevelopment.meteorclient.utils.render.color.Color(1, 1, 2, (int) Math.round(255 * (0.80 + 0.10 * hov))), 0.45, height * 0.6);
            if (hov > 0) { // hovered: the pill INVERTS -- white pill, black text (user 12-03: "dont change the kfc pill to the rainbow")
                meteordevelopment.meteorclient.utils.render.color.Color white = new meteordevelopment.meteorclient.utils.render.color.Color(255, 255, 255, (int) Math.round(245 * hov));
                meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.glass(renderer, x, py, width, height, r, white, 0.45, height * 0.6); // (clear at the top like the black pill)
            }
            int ink = (int) Math.round(255 * (1 - hov));
            textInk = new meteordevelopment.meteorclient.utils.render.color.Color(ink, ink, ink, 255);
            meteordevelopment.meteorclient.gui.renderer.VoxelbitGlass.led(renderer, x, py, width, height, r, meteordevelopment.meteorclient.utils.render.VoxelbitUi.LED_W * meteordevelopment.meteorclient.MeteorClient.mc.getWindow().getGuiScale(), 3.0, phase, 1.0); // (Meteor draws in screen px: the main menu's 0.55 GUI units x the GUI scale, x2 -- user 12-03 "twice as thick"; 1 px soft edges, the thin hard band sparkled)
        } else {
            renderBackground(renderer, this, pressed, mouseOver);
        }

        if (text != null) {
            renderer.text(text, x + width / 2 - textWidth / 2, ty + (height - theme.textHeight()) / 2, textInk != null ? textInk : theme.textColor.get(), false);
        }
        else {
            double ts = theme.textHeight();
            renderer.quad(x + width / 2 - ts / 2, ty + (height - ts) / 2, ts, ts, texture, textInk != null ? textInk : theme.textColor.get());
        }
    }
}
