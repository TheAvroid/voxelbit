/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.mojang.blaze3d.platform.cursor.CursorType;
import meteordevelopment.meteorclient.utils.render.VoxelbitCursor;
import org.lwjgl.sdl.SDLMouse;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** BitClient: every pointer Minecraft would pick (arrow, hand, text beam...) is voxelbit's white ring instead. */
@Mixin(CursorType.class)
public abstract class VoxelbitCursorMixin {
    @Inject(method = "select", at = @At("HEAD"), cancellable = true)
    private void bitclient$ring(CallbackInfo ci) {
        long ring = VoxelbitCursor.current(); // (the plain ring, or a step of the click fade)
        if (ring == 0) return;
        SDLMouse.SDL_SetCursor(ring);
        ci.cancel();
    }
}
