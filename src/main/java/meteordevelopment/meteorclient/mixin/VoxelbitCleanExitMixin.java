/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import net.minecraft.client.main.Main;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient (user 2026-12-03: "when I close my client, multimc opens up again"): once the game has closed and saved,
 * Minecraft's main() starts its shutdown watchdog and returns, leaving the JVM to exit when the last non-daemon
 * thread ends. Baritone's CachedWorld pool threads never end, so the watchdog fired 15 s later, wrote a
 * "Client shutdown from post-main" crash report and exited with -8 -- MultiMC read that as a crash and came back.
 * Exiting with 0 straight after the watchdog starts ends the process cleanly; the watchdog (a daemon thread) still
 * covers a shutdown hook that hangs.
 */
@Mixin(Main.class)
public abstract class VoxelbitCleanExitMixin {
    @Inject(method = "main", at = @At(value = "INVOKE", target = "Lcom/mojang/blaze3d/platform/ClientShutdownWatchdog;startShutdownWatchdog(Ljava/lang/String;ZLnet/minecraft/client/Minecraft;Lnet/minecraft/client/main/GameConfig;J)V", shift = At.Shift.AFTER))
    private static void bitclient$exitCleanly(String[] args, CallbackInfo ci) {
        System.exit(0);
    }
}
