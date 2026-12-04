/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractScrollArea;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.resources.Identifier;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

/** BitClient (VoxelbitUi.scrollTrack / scrollThumb): a faint groove and a slim light pill for every scrollbar. */
@Mixin(AbstractScrollArea.class)
public abstract class VoxelbitScrollMixin {
    @Redirect(method = "extractScrollbar", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;blitSprite(Lcom/mojang/renderpearl/api/pipeline/RenderPipeline;Lnet/minecraft/resources/Identifier;IIII)V"))
    private void bitclient$voxelbitScrollbar(GuiGraphicsExtractor graphics, RenderPipeline pipeline, Identifier sprite, int x, int y, int w, int h) {
        AbstractWidget self = (AbstractWidget) (Object) this;
        // (the track spans the whole area; the thumb is shorter)
        if (y == self.getY() && h == self.getHeight()) VoxelbitUi.scrollTrack(graphics, x, y, w, h);
        else VoxelbitUi.scrollThumb(graphics, x, y, w, h, self.isHovered());
    }
}
