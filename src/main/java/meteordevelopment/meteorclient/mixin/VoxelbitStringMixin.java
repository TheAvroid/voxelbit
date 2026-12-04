/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractStringWidget;
import net.minecraft.util.ARGB;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: a screen's title (marked by VoxelbitTitleHeaderMixin) in Jost capitals, a size up, white. */
@Mixin(AbstractStringWidget.class)
public abstract class VoxelbitStringMixin {
    @Inject(method = "extractWidgetRenderState", at = @At("HEAD"), cancellable = true)
    private void bitclient$heading(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        AbstractStringWidget self = (AbstractStringWidget) (Object) this;
        // A heading = the header's title (addTitleHeader), or any text widget showing the screen's own title
        // (Options puts its title in a sub-layout of the header).
        net.minecraft.client.gui.screens.Screen screen = net.minecraft.client.Minecraft.getInstance().gui.screen();
        boolean heading = VoxelbitUi.TITLES.containsKey(self) || (screen != null && self.getMessage().equals(screen.getTitle()));
        if (!heading) return;
        // (centred on the widget, not squeezed into its vanilla-font width)
        int cx = self.getX() + self.getWidth() / 2;
        VoxelbitUi.jost(graphics, VoxelbitUi.caps(self.getMessage()), cx - 300, self.getY(), 600, self.getHeight(), 1.25, ARGB.color(255, 255, 255, 255));
        ci.cancel();
    }
}
