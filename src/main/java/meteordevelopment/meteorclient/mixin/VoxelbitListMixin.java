/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractSelectionList;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitUi): lists sit on dark glass (no dirt), no separator lines, the picked row a glass pill + LED. */
@Mixin(AbstractSelectionList.class)
public abstract class VoxelbitListMixin {
    @Inject(method = "extractListBackground", at = @At("HEAD"), cancellable = true)
    private void bitclient$panel(GuiGraphicsExtractor graphics, CallbackInfo ci) {
        AbstractSelectionList<?> self = (AbstractSelectionList<?>) (Object) this;
        VoxelbitUi.listPanel(graphics, self.getX(), self.getY(), self.getWidth(), self.getHeight(), Minecraft.getInstance().level != null);
        ci.cancel();
    }

    @Inject(method = "extractListSeparators", at = @At("HEAD"), cancellable = true)
    private void bitclient$noSeparators(GuiGraphicsExtractor graphics, CallbackInfo ci) {
        ci.cancel();
    }

    @Inject(method = "extractSelection", at = @At("HEAD"), cancellable = true)
    private void bitclient$selection(GuiGraphicsExtractor graphics, AbstractSelectionList.Entry<?> entry, int outlineColor, CallbackInfo ci) {
        AbstractSelectionList<?> self = (AbstractSelectionList<?>) (Object) this;
        VoxelbitUi.selection(graphics, entry.getX(), entry.getY(), entry.getWidth(), entry.getHeight(), self.isFocused());
        ci.cancel();
    }
}
