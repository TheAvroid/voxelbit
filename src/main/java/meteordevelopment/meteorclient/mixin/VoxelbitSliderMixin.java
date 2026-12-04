/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitUi;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.AbstractSliderButton;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitUi.slider): a glass track, the LED fill to the value, voxelbit's white knob, a Jost label. */
@Mixin(AbstractSliderButton.class)
public abstract class VoxelbitSliderMixin {
    @Shadow
    protected double value;

    @Shadow
    protected abstract void handleCursor(GuiGraphicsExtractor graphics);

    @Inject(method = "extractWidgetRenderState", at = @At("HEAD"), cancellable = true)
    private void bitclient$voxelbitSlider(GuiGraphicsExtractor graphics, int mouseX, int mouseY, float a, CallbackInfo ci) {
        AbstractSliderButton self = (AbstractSliderButton) (Object) this;
        VoxelbitUi.slider(graphics, self, this.value);
        VoxelbitUi.label(graphics, self, self.getMessage(), 2);
        this.handleCursor(graphics);
        ci.cancel();
    }
}
