/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitText;
import net.minecraft.client.renderer.state.gui.GuiTextRenderState;
import net.minecraft.util.FormattedCharSequence;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Mutable;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient (VoxelbitText): text a menu hands the GUI names Jost outright -- its glyphs are drawn after the switch is off. */
@Mixin(GuiTextRenderState.class)
public abstract class VoxelbitTextStateMixin {
    @Shadow
    @Final
    @Mutable
    private FormattedCharSequence text;

    @Inject(method = "<init>", at = @At("RETURN"))
    private void bitclient$modernText(CallbackInfo ci) {
        if (VoxelbitText.on()) this.text = VoxelbitText.jost(this.text);
    }
}
