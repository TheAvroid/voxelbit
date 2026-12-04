/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.v2.WrapWithCondition;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.worldselection.WorldSelectionList;
import net.minecraft.resources.Identifier;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

/**
 * BitClient (user 2026-12-02: "remove this light grey box and the arrow"): a hovered world's icon keeps its picture --
 * no grey shade over it, no play arrow (the row's glass pill already shows it is picked). Error / warning marks stay.
 */
@Mixin(WorldSelectionList.WorldListEntry.class)
public abstract class VoxelbitWorldEntryMixin {
    @WrapWithCondition(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;fill(IIIII)V"))
    private boolean bitclient$noGreyBox(GuiGraphicsExtractor graphics, int x0, int y0, int x1, int y1, int color) {
        return false;
    }

    @WrapWithCondition(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;blitSprite(Lcom/mojang/renderpearl/api/pipeline/RenderPipeline;Lnet/minecraft/resources/Identifier;IIII)V"))
    private boolean bitclient$noPlayArrow(GuiGraphicsExtractor graphics, RenderPipeline pipeline, Identifier sprite, int x, int y, int w, int h) {
        String path = sprite.getPath();
        return !(path.endsWith("/join") || path.endsWith("/join_highlighted"));
    }
}
