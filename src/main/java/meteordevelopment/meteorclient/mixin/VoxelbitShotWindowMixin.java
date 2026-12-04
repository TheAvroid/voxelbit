/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitTitleShot;
import com.mojang.blaze3d.platform.Window;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyArg;

/** BitClient dev capture (-Dbitclient.titleShot=...): the window is created HIDDEN, so the run never shows on screen. */
@Mixin(Window.class)
public abstract class VoxelbitShotWindowMixin {
    @ModifyArg(method = "createWindow", at = @At(value = "INVOKE", target = "Lcom/mojang/renderpearl/api/device/GpuBackend;createWindow(Ljava/lang/String;IIJ)J"), index = 3)
    private long bitclient$hiddenForShot(long flags) {
        return VoxelbitTitleShot.ACTIVE ? flags | 0x8L /* SDL_WINDOW_HIDDEN */ : flags;
    }
}
