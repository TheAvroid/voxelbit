/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.v2.WrapWithCondition;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import meteordevelopment.meteorclient.utils.render.AppleLoadingVideo;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.LoadingOverlay;
import net.minecraft.resources.Identifier;
import net.minecraft.util.ARGB;
import net.minecraft.util.Mth;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.Redirect;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.function.IntSupplier;

/** BitClient: the voxelbit apple loop instead of the Mojang Studios logo. */
@Mixin(LoadingOverlay.class)
public abstract class LoadingOverlayMixin {
    @Shadow
    private float currentProgress;

    /** The brand background (red / black) becomes the apple room's grey. */
    @Redirect(method = "extractRenderState", at = @At(value = "INVOKE", target = "Ljava/util/function/IntSupplier;getAsInt()I"))
    private int bitclient$background(IntSupplier brandBackground) {
        return AppleLoadingVideo.BACKGROUND;
    }

    /** The logo is drawn as two halves: the left half (u < 0) draws the video, both halves are skipped. */
    @WrapWithCondition(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;blit(Lcom/mojang/renderpearl/api/pipeline/RenderPipeline;Lnet/minecraft/resources/Identifier;IIFFIIIIIII)V"))
    private boolean bitclient$replaceLogo(GuiGraphicsExtractor graphics, RenderPipeline pipeline, Identifier texture, int x, int y, float u, float v, int width, int height, int srcWidth, int srcHeight, int textureWidth, int textureHeight, int color) {
        if (u < 0) AppleLoadingVideo.draw(graphics, ARGB.alpha(color) / 255f);
        return false;
    }

    /** voxelbit's loading LED pill instead of the square bar (VoxelbitUi.loadingPill -- placed as voxelbit places it). */
    @Inject(method = "extractProgressBar", at = @At("HEAD"), cancellable = true)
    private void bitclient$progressBar(GuiGraphicsExtractor graphics, int x0, int y0, int x1, int y1, float fade, CallbackInfo ci) {
        meteordevelopment.meteorclient.utils.render.VoxelbitUi.loadingPill(graphics, this.currentProgress, fade);
        ci.cancel();
    }
}
