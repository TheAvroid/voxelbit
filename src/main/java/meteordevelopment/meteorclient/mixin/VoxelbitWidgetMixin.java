/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitTitleScreen;
import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.ActiveTextCollector;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.AbstractSliderButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.TabButton;
import net.minecraft.network.chat.Component;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient (VoxelbitUi): remembers the graphics of the widget being drawn, and gives buttons, sliders and tabs their
 * label in Jost capitals (riding the pill's hover lift) instead of the scrolling Minecraft-font string.
 */
@Mixin(AbstractWidget.class)
public abstract class VoxelbitWidgetMixin {
    @Inject(method = "extractRenderState", at = @At("HEAD"))
    private void bitclient$graphics(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        VoxelbitUi.graphics = graphics;
    }

    @Inject(method = "extractScrollingStringOverContents", at = @At("HEAD"), cancellable = true)
    private void bitclient$jostLabel(ActiveTextCollector output, Component message, int margin, CallbackInfo ci) {
        AbstractWidget self = (AbstractWidget) (Object) this;
        if (!(self instanceof AbstractButton || self instanceof AbstractSliderButton || self instanceof TabButton)) return;
        if (self instanceof AbstractButton b && VoxelbitTitleScreen.owns(b)) return;
        GuiGraphicsExtractor g = VoxelbitUi.graphics;
        if (g == null) return;
        VoxelbitUi.label(g, self, message, margin);
        ci.cancel();
    }
}
