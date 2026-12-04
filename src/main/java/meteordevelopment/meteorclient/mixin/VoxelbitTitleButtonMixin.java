/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitTitleScreen;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.SpriteIconButton;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient, the title screen's buttons:
 *   - TEXT buttons: the vanilla look (stone sprite + Minecraft font) is not drawn at all -- since 2026-12-03 each is an
 *     ICON CIRCLE (VoxelbitTitleScreen.circle -> VoxelbitUi.circleButton), drawn here in the vanilla stream so the
 *     icon lands on the glass (they were pills drawn after the vanilla GUI);
 *   - ICON buttons: the stone background becomes a round glass disc, drawn here in the vanilla stream so the vanilla
 *     icon still lands on top (sprites VoxelbitTitleScreen pushed through a GUI render state of its own never showed).
 * Hover state, tooltips, clicks, sounds and keyboard focus all stay vanilla.
 */
@Mixin(AbstractButton.class)
public abstract class VoxelbitTitleButtonMixin {
    @Inject(method = "extractWidgetRenderState", at = @At("HEAD"), cancellable = true)
    private void bitclient$skipOnTitle(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        AbstractButton self = (AbstractButton) (Object) this;
        if (!(self instanceof SpriteIconButton) && VoxelbitTitleScreen.owns(self)) {
            // the title screen's icon circles (2026-12-03): glass + LED + icon, all in the vanilla stream
            VoxelbitTitleScreen.circle(graphics, self);
            ci.cancel();
        }
    }

    @Inject(method = "extractDefaultSprite", at = @At("HEAD"), cancellable = true)
    private void bitclient$discOnTitle(GuiGraphicsExtractor graphics, CallbackInfo ci) {
        AbstractButton self = (AbstractButton) (Object) this;
        if (self instanceof SpriteIconButton && VoxelbitTitleScreen.owns(self)) {
            VoxelbitTitleScreen.disc(graphics, self);
            ci.cancel();
        } else if (!VoxelbitTitleScreen.owns(self)) {
            // Every other screen's button: voxelbit's pill, in the vanilla stream (VoxelbitUi.button).
            meteordevelopment.meteorclient.utils.render.VoxelbitUi.button(graphics, self);
            ci.cancel();
        }
    }
}
