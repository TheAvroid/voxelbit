/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.MojangPillBar;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.LoadingOverlay;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: Mojang's loading screen as Mojang made it, but its progress bar pill shaped (MojangPillBar; 2026-12-03). */
@Mixin(LoadingOverlay.class)
public abstract class MojangPillBarMixin {
    @Shadow
    private float currentProgress;

    @Inject(method = "extractProgressBar", at = @At("HEAD"), cancellable = true)
    private void bitclient$pillBar(GuiGraphicsExtractor graphics, int x0, int y0, int x1, int y1, float fade, CallbackInfo ci) {
        MojangPillBar.draw(graphics, x0, y0, x1, y1, this.currentProgress, fade);
        ci.cancel();
    }
}
