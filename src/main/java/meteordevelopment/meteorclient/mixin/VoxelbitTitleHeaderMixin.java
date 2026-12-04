/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.components.StringWidget;
import net.minecraft.client.gui.layouts.HeaderAndFooterLayout;
import net.minecraft.client.gui.layouts.LayoutElement;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyArg;

/** BitClient: marks a screen's title (the header's StringWidget) so it is written as a voxelbit heading. */
@Mixin(HeaderAndFooterLayout.class)
public abstract class VoxelbitTitleHeaderMixin {
    @ModifyArg(method = "addTitleHeader", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/layouts/FrameLayout;addChild(Lnet/minecraft/client/gui/layouts/LayoutElement;)Lnet/minecraft/client/gui/layouts/LayoutElement;"), index = 0)
    private LayoutElement bitclient$markTitle(LayoutElement child) {
        if (child instanceof StringWidget title) VoxelbitUi.TITLES.put(title, Boolean.TRUE);
        return child;
    }
}
