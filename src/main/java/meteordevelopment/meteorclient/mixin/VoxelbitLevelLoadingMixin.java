/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import net.minecraft.util.ARGB;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.Font;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import meteordevelopment.meteorclient.utils.render.VoxelbitJoinGate;
import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.screens.LevelLoadingScreen;
import net.minecraft.client.multiplayer.LevelLoadTracker;
import net.minecraft.network.chat.Component;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

/**
 * BitClient (VoxelbitJoinGate): the loading-terrain screen stays up until the world is built and the frames are steady.
 * Its line in our capitals, LOADING TERRAIN (user 2026-12-02: "have the loading terrain text be all capitalized").
 */
@Mixin(LevelLoadingScreen.class)
public abstract class VoxelbitLevelLoadingMixin {
    @Redirect(method = "tick", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/multiplayer/LevelLoadTracker;isLevelReady()Z"))
    private boolean bitclient$waitForSmooth(LevelLoadTracker tracker) {
        return VoxelbitJoinGate.release(tracker.isLevelReady());
    }

    // (THE SPACING AS EVERYWHERE ELSE -- user 2026-12-02: "the spacing here is wrong ... make it match the spacing as everything
    //  else": it was vanilla's text in capitals with no tracking; now drawn as the screens' headings are -- VoxelbitUi.jost,
    //  Jost capitals with the 0.26 em tracking, 1.25 x, white, no shadow -- centred where vanilla centred it)
    @WrapOperation(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;centeredText(Lnet/minecraft/client/gui/Font;Lnet/minecraft/network/chat/Component;III)V"))
    private void bitclient$heading(GuiGraphicsExtractor graphics, Font font, Component text, int x, int y, int color, Operation<Void> original) {
        VoxelbitUi.jost(graphics, VoxelbitUi.caps(text), x - 300, y, 600, 9, 1.25, ARGB.color(ARGB.alpha(color) == 0 ? 255 : ARGB.alpha(color), 255, 255, 255));
    }
}
