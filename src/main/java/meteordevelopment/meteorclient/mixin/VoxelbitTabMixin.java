/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.tabs.MenuTabBar;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitUi.tab): menu tabs (create world...) are voxelbit's top pills, the selected one LED-filled. */
@Mixin(MenuTabBar.MenuTabButton.class)
public abstract class VoxelbitTabMixin {
    @Inject(method = "extractWidgetRenderState", at = @At("HEAD"), cancellable = true)
    private void bitclient$voxelbitTab(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        MenuTabBar.MenuTabButton self = (MenuTabBar.MenuTabButton) (Object) this;
        VoxelbitUi.tab(graphics, self, self.isSelected());
        VoxelbitUi.label(graphics, self, self.getMessage(), 2);
        ci.cancel();
    }
}
