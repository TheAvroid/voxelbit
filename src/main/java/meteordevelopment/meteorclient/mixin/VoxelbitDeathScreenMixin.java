/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.voxel.DeathWaypoint;
import net.minecraft.client.gui.components.Checkbox;
import net.minecraft.client.gui.screens.DeathScreen;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.network.chat.Component;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient (user 2026-12-02): a DEATH WAYPOINT check box on the death screen, centred under Respawn / Title Screen --
 * on, the death leaves a waypoint; off, it does not. Remembered between deaths and launches (DeathWaypoint). Unlike the
 * two buttons it is never greyed out for the first second, so it can be set before Respawn is.
 */
@Mixin(DeathScreen.class)
public abstract class VoxelbitDeathScreenMixin extends Screen {
    protected VoxelbitDeathScreenMixin(Component title) {
        super(title);
    }

    @Inject(method = "init", at = @At("TAIL"))
    private void bitclient$deathWaypointBox(CallbackInfo ci) {
        Checkbox box = Checkbox.builder(Component.literal("Death waypoint"), this.font)
            .selected(DeathWaypoint.enabled())
            .onValueChange((checkbox, value) -> DeathWaypoint.set(value))
            .build();
        box.setPosition(this.width / 2 - box.getWidth() / 2, this.height / 4 + 124);
        this.addRenderableWidget(box);
    }
}
