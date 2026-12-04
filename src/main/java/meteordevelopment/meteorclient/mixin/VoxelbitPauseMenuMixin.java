/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.layouts.GridLayout;
import net.minecraft.client.gui.layouts.LayoutElement;
import net.minecraft.client.gui.layouts.LayoutSettings;
import net.minecraft.client.gui.layouts.LinearLayout;
import net.minecraft.client.gui.screens.PauseScreen;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient (user 2026-12-02: "remove these button"): the pause menu's row of round icon buttons -- report bugs,
 * feedback, friends, player reporting -- is never added to its grid, so it leaves no gap either.
 */
@Mixin(PauseScreen.class)
public abstract class VoxelbitPauseMenuMixin {
    @WrapOperation(method = "createPauseMenu", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/layouts/GridLayout$RowHelper;addChild(Lnet/minecraft/client/gui/layouts/LayoutElement;ILnet/minecraft/client/gui/layouts/LayoutSettings;)Lnet/minecraft/client/gui/layouts/LayoutElement;"))
    private LayoutElement bitclient$noIconRow(GridLayout.RowHelper helper, LayoutElement child, int columns, LayoutSettings settings, Operation<LayoutElement> original) {
        if (child instanceof LinearLayout) return child; // (the icon row -- the only LinearLayout the pause grid gets)
        return original.call(helper, child, columns, settings);
    }

    // ---------------------------------------------------------------- THE GAME MENU 25% SMALLER
    // (user 2026-12-02: "shrink the game menu UI by 25%"): every pill 3/4 as wide and tall (20 -> 15 -- the Jost label
    // follows the height, VoxelbitUi.label), the gaps between them 4 -> 3 and the gap under the title 50 -> 38, then
    // vanilla lays the grid out and centres it as before. A full-width pill stays exactly two half pills and their gap.
    private static final float BITCLIENT_SCALE = 0.75f;
    private static final int BITCLIENT_PAD = 3;

    @WrapOperation(method = "createPauseMenu", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/layouts/LayoutSettings;padding(IIII)Lnet/minecraft/client/gui/layouts/LayoutSettings;"))
    private LayoutSettings bitclient$smallerGaps(LayoutSettings settings, int left, int top, int right, int bottom, Operation<LayoutSettings> original) {
        return original.call(settings, left == 4 ? BITCLIENT_PAD : left, top == 4 ? BITCLIENT_PAD : top, right == 4 ? BITCLIENT_PAD : right, bottom == 4 ? BITCLIENT_PAD : bottom);
    }

    @WrapOperation(method = "createPauseMenu", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/layouts/LayoutSettings;paddingTop(I)Lnet/minecraft/client/gui/layouts/LayoutSettings;"))
    private LayoutSettings bitclient$smallerTitleGap(LayoutSettings settings, int top, Operation<LayoutSettings> original) {
        return original.call(settings, Math.round(top * BITCLIENT_SCALE));
    }

    @WrapOperation(method = "createPauseMenu", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/layouts/GridLayout;arrangeElements()V"))
    private void bitclient$smallerPills(GridLayout grid, Operation<Void> original) {
        final int half = Math.round(98 * BITCLIENT_SCALE);
        grid.visitWidgets((AbstractWidget w) -> {
            int width = w.getWidth() == 204 ? 2 * half + 2 * BITCLIENT_PAD : Math.round(w.getWidth() * BITCLIENT_SCALE);
            w.setSize(width, Math.round(w.getHeight() * BITCLIENT_SCALE));
        });
        original.call(grid);
    }

    // ---------------------------------------------------------------- CENTRED ON THE SCREEN
    // (user 2026-12-03: "make the game menu centered on the screen"): vanilla hangs the grid at 25% of the height and the
    // title at y 40 -- VoxelbitUi.centrePauseMenu moves title + pills together so the block sits in the middle.
    @Inject(method = "init", at = @At("TAIL"))
    private void bitclient$centre(CallbackInfo ci) {
        meteordevelopment.meteorclient.utils.render.VoxelbitUi.centrePauseMenu((PauseScreen) (Object) this);
    }
}
