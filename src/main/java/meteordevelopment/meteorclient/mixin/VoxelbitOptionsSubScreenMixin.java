/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitMenuScale;
import net.minecraft.client.gui.layouts.HeaderAndFooterLayout;
import net.minecraft.client.gui.screens.options.OptionsSubScreen;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: every options sub-screen's own pills (Done and the like) 25% smaller before the layout -- the list's are OptionsList's. */
@Mixin(OptionsSubScreen.class)
public abstract class VoxelbitOptionsSubScreenMixin {
    @Shadow @Final public HeaderAndFooterLayout layout;

    @Inject(method = "init", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/screens/options/OptionsSubScreen;repositionElements()V"))
    private void bitclient$smallerPills(CallbackInfo ci) {
        VoxelbitMenuScale.shrinkPills(layout);
    }
}
