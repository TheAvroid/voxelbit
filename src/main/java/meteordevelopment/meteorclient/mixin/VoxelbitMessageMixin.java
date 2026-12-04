/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.FocusableTextWidget;
import net.minecraft.client.gui.screens.GenericMessageScreen;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient: a GenericMessageScreen's one line ("PREPARING RESOURCES", "SAVING WORLD"...) as our pill
 * ({@link VoxelbitUi#message}) instead of vanilla's black box + grey outline (sized for the vanilla font, so our Jost
 * capitals ran out of it). Other FocusableTextWidgets (multi-line notices) keep vanilla's look.
 */
@Mixin(FocusableTextWidget.class)
public abstract class VoxelbitMessageMixin {
    @Inject(method = "extractWidgetRenderState", at = @At("HEAD"), cancellable = true)
    private void bitclient$messagePill(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        if (!(Minecraft.getInstance().gui.screen() instanceof GenericMessageScreen)) return;
        VoxelbitUi.message(graphics, (FocusableTextWidget) (Object) this);
        ci.cancel();
    }
}
