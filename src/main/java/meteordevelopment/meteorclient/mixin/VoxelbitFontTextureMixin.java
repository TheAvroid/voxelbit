/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.textures.FilterMode;
import net.minecraft.client.gui.font.FontTexture;
import net.minecraft.client.gui.font.GlyphRenderTypes;
import net.minecraft.client.renderer.texture.AbstractTexture;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.function.Supplier;

/**
 * BitClient: JOST SAMPLED SMOOTHLY (user 2026-12-03: "theres noise around the text all over the UI's -- clean it up").
 * Minecraft samples every font atlas NEAREST -- right for its pixel font, wrong for a smooth TrueType face drawn smaller
 * than it was rasterised: each screen pixel took one texel of the 6x oversampled glyph, so the soft edges broke into
 * specks. Jost's sheets (the font id is in the texture's label) are sampled LINEAR instead, and jost.json's oversample
 * is now near the size it is drawn at (3), so the filter only ever shrinks a little. The pixel fonts are untouched.
 */
@Mixin(FontTexture.class)
public abstract class VoxelbitFontTextureMixin extends AbstractTexture {
    @Inject(method = "<init>", at = @At("RETURN"))
    private void bitclient$smoothJost(Supplier<String> label, GlyphRenderTypes renderTypes, boolean colored, CallbackInfo ci) {
        String name;
        try {
            name = label.get();
        } catch (Throwable t) {
            return;
        }
        if (name != null && name.contains("bitclient:jost")) sampler = RenderSystem.getSamplerCache().getRepeat(FilterMode.LINEAR);
    }
}
