/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitText;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.Screen;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitText): the modern-text switch is on while a menu lays itself out and while it draws. */
@Mixin(Screen.class)
public abstract class VoxelbitScreenTextMixin {
    @Inject(method = "extractRenderStateWithTooltipAndSubtitles", at = @At("HEAD"))
    private void bitclient$drawIn(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        VoxelbitText.enter();
    }

    @Inject(method = "extractRenderStateWithTooltipAndSubtitles", at = @At("RETURN"))
    private void bitclient$drawOut(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        VoxelbitText.exit();
    }

    @Inject(method = "init(II)V", at = @At("HEAD"))
    private void bitclient$layoutIn(int width, int height, CallbackInfo ci) {
        VoxelbitText.enter();
    }

    @Inject(method = "init(II)V", at = @At("RETURN"))
    private void bitclient$layoutOut(int width, int height, CallbackInfo ci) {
        VoxelbitText.exit();
    }

    @Inject(method = "rebuildWidgets", at = @At("HEAD"))
    private void bitclient$rebuildIn(CallbackInfo ci) {
        VoxelbitText.enter();
    }

    @Inject(method = "rebuildWidgets", at = @At("RETURN"))
    private void bitclient$rebuildOut(CallbackInfo ci) {
        VoxelbitText.exit();
    }

    @Inject(method = "repositionElements", at = @At("HEAD"))
    private void bitclient$repositionIn(CallbackInfo ci) {
        VoxelbitText.enter();
    }

    @Inject(method = "repositionElements", at = @At("RETURN"))
    private void bitclient$repositionOut(CallbackInfo ci) {
        VoxelbitText.exit();
    }
}
