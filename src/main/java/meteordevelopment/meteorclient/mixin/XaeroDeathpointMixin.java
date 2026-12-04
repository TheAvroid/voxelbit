/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.voxel.DeathWaypoint;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Pseudo;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient (user 2026-12-02, the death screen's DEATH WAYPOINT box): Xaero's Minimap makes its deathpoint as the player
 * respawns -- its mixin on LocalPlayer.respawn calls XaeroMinimapCore.beforeRespawn, which does only that -- so with the
 * box off that call is skipped and no deathpoint is made. @Pseudo + require 0: nothing happens without Xaero's Minimap.
 * (Xaero's own "Deathpoints" setting still applies on top: off there, the box cannot turn it on.)
 */
@Pseudo
@Mixin(targets = "xaero.common.core.XaeroMinimapCore", remap = false)
public abstract class XaeroDeathpointMixin {
    @Inject(method = "beforeRespawn", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private static void bitclient$noDeathpoint(CallbackInfo ci) {
        if (!DeathWaypoint.enabled()) ci.cancel();
    }
}
