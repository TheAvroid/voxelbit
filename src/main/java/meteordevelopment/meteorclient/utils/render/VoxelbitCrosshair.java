/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import com.mojang.blaze3d.platform.Window;
import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.resources.Identifier;
import net.minecraft.util.ARGB;

/**
 * voxelbit's crosshair (engine ui/app_hud.cpp drawCrosshair + shaders/Crosshair.ps.slang): a ring inverting what is
 * under it, drawn in framebuffer pixels (2x sprite from 2160 lines up).
 *   - 25% BIGGER than voxelbit's (user 2026-12-02: "make the cursor circle 25% bigger"): outer radius 15 px, 3.75 px line.
 *   - THE CLICK RING (user 2026-12-02: "when clicking, show the green circle around the cursor"): voxelbit's hit-marker
 *     ring (Hitmarker.ps.slang's ring, now the mango's orange (lime until 12-03), 3 px out from the crosshair, fading over 250 ms -- kHitMarkMs),
 *     scaled with it: 18.75..22.5 px. Fired by any mouse press (VoxelbitCursor.tick).
 */
public final class VoxelbitCrosshair {
    private static final Identifier RING = MeteorClient.identifier("hud/crosshair_ring");
    private static final Identifier RING_2X = MeteorClient.identifier("hud/crosshair_ring_2x");
    private static final Identifier CLICK = MeteorClient.identifier("hud/click_ring");
    private static final Identifier CLICK_2X = MeteorClient.identifier("hud/click_ring_2x");

    /** The click ring's colour: voxelbit's LIME (Hitmarker.ps.slang: 140, 255, 31) -- back from the mango's orange
     *  (user 2026-12-03: "make the orange around the cursor ring lime green like before, not orange"; orange f18c39 for
     *  a few hours that day). Used by the in-game ring here and the menu pointer (VoxelbitCursor). */
    public static final int RING_R = 140, RING_G = 255, RING_B = 31;
    public static final double CLICK_MS = 250.0;

    private VoxelbitCrosshair() {}

    public static void draw(GuiGraphicsExtractor graphics) {
        if (!MeteorClient.mc.mouseHandler.isMouseGrabbed()) return; // a menu is up: the mouse pointer IS the ring now, no second one left in the middle (user 12-03)
        Window window = MeteorClient.mc.getWindow();
        int wPx = window.getWidth(), hPx = window.getHeight();
        int guiScale = Math.max(1, window.getGuiScale());

        int scale = Math.max(1, hPx / 1080);
        int size = 32 * scale, clickSize = 48 * scale;

        graphics.pose().pushMatrix();
        graphics.pose().scale(1f / guiScale, 1f / guiScale); // draw in framebuffer pixels
        graphics.blitSprite(RenderPipelines.CROSSHAIR, scale >= 2 ? RING_2X : RING, wPx / 2 - size / 2, hPx / 2 - size / 2, size, size);

        double age = VoxelbitCursor.clickAgeMs();
        if (age >= 0 && age < CLICK_MS) {
            int a = (int) Math.round(255 * (1 - age / CLICK_MS));
            graphics.blitSprite(RenderPipelines.GUI_TEXTURED, scale >= 2 ? CLICK_2X : CLICK, wPx / 2 - clickSize / 2, hPx / 2 - clickSize / 2,
                clickSize, clickSize, ARGB.color(a, RING_R, RING_G, RING_B));
        }
        graphics.pose().popMatrix();
    }
}
