/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitSounds;
import meteordevelopment.meteorclient.utils.render.VoxelbitTitleScreen;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.input.InputWithModifiers;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: QUIT GAME on the title screen plays voxelbit's exit tune and closes the game as it ends (VoxelbitSounds.quit). */
@Mixin(Button.class)
public abstract class VoxelbitQuitMixin {
    @Unique
    private static boolean bitclient$quitting;

    @Inject(method = "onPress", at = @At("HEAD"), cancellable = true)
    private void bitclient$exitTune(InputWithModifiers input, CallbackInfo ci) {
        Button self = (Button) (Object) this;
        if (!VoxelbitTitleScreen.owns(self) || !"menu.quit".equals(VoxelbitTitleScreen.key(self))) return;
        if (!bitclient$quitting) {
            bitclient$quitting = true;
            VoxelbitSounds.quit();
        }
        ci.cancel();
    }
}
