/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.MangoBackground;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.Screen;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient: every menu that would show the panorama (Singleplayer, Multiplayer, Options... -- anything opened from the
 * title screen, no world loaded) shows the menu background instead (user 2026-12-02: "the background for singleplayer and
 * multiplayer, use the same video as the main menu" + "do options too"); since 2026-12-03 that is the spinning mango
 * (MangoBackground: "if the user goes to another menu, keep the mango spinning" -- one playhead for all). The vanilla menu
 * shade still goes over it.
 * The title screen itself draws the video through its own redirect (TitleScreenMixin), not through here.
 */
@Mixin(Screen.class)
public abstract class VoxelbitScreenBackgroundMixin {
    @Inject(method = "extractPanorama", at = @At("HEAD"), cancellable = true)
    private void bitclient$titleVideo(GuiGraphicsExtractor graphics, float a, CallbackInfo ci) {
        if (!MangoBackground.available()) return;
        MangoBackground.draw(graphics);
        ci.cancel();
    }
}
