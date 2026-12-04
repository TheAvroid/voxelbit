/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.Screen;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitUi.menuShade): the textured menu shade becomes voxelbit's dark glass (the blur stays). */
@Mixin(Screen.class)
public abstract class VoxelbitMenuShadeMixin {
    @Inject(method = "extractMenuBackground(Lnet/minecraft/client/gui/GuiGraphicsExtractor;IIII)V", at = @At("HEAD"), cancellable = true)
    private void bitclient$glassShade(GuiGraphicsExtractor graphics, int x, int y, int width, int height, CallbackInfo ci) {
        VoxelbitUi.menuShade(graphics, x, y, width, height, Minecraft.getInstance().level != null);
        ci.cancel();
    }
}
