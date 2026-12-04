/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitSounds;
import meteordevelopment.meteorclient.utils.render.VoxelbitTitleScreen;
import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.sounds.SoundManager;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: every vanilla widget click plays voxelbit's UI cue (VoxelbitSounds) instead of the stone click. */
@Mixin(AbstractWidget.class)
public abstract class VoxelbitUiSoundMixin {
    @Inject(method = "playDownSound", at = @At("HEAD"), cancellable = true)
    private void bitclient$voxelbitCue(SoundManager soundManager, CallbackInfo ci) {
        AbstractWidget self = (AbstractWidget) (Object) this;
        // (QUIT GAME on the title screen plays the exit tune itself -- VoxelbitQuitMixin)
        if (!(self instanceof AbstractButton b && VoxelbitTitleScreen.owns(b) && "menu.quit".equals(VoxelbitTitleScreen.key(b)))) {
            VoxelbitSounds.click(self);
        }
        ci.cancel();
    }

    /** Anything else that asks for the stock click (list entries and the like): voxelbit's select. */
    @Inject(method = "playButtonClickSound", at = @At("HEAD"), cancellable = true)
    private static void bitclient$voxelbitSelect(SoundManager soundManager, CallbackInfo ci) {
        VoxelbitSounds.play(VoxelbitSounds.Cue.SELECT);
        ci.cancel();
    }
}
