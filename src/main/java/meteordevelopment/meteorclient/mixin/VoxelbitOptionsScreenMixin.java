/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitMenuScale;
import net.minecraft.client.gui.layouts.HeaderAndFooterLayout;
import net.minecraft.client.gui.screens.options.OptionsScreen;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: the Options screen's pills (FOV, Online, the grid, Done) 25% smaller before vanilla lays them out -- VoxelbitMenuScale. */
@Mixin(OptionsScreen.class)
public abstract class VoxelbitOptionsScreenMixin {
    @Shadow @Final private HeaderAndFooterLayout layout;

    @Inject(method = "init", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/screens/options/OptionsScreen;repositionElements()V"))
    private void bitclient$smallerPills(CallbackInfo ci) {
        VoxelbitMenuScale.shrinkPills(layout);
    }
}
