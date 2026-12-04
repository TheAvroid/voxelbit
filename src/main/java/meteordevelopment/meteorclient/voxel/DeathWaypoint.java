/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import meteordevelopment.meteorclient.MeteorClient;

import java.io.File;
import java.nio.file.Files;

/**
 * BitClient (user 2026-12-02: "when I die, on the death screen, have an option for death waypoint check box. on or off"):
 * whether a death leaves a waypoint. The box on the death screen (VoxelbitDeathScreenMixin) sets it; Xaero's Minimap makes
 * its deathpoint as you RESPAWN (XaeroMinimapCore.beforeRespawn -- XaeroDeathpointMixin skips that when off), so the box
 * decides this death too; Meteor's Waypoints module (off by default here) checks it as well. Kept between launches in
 * bitclient/death-waypoint.txt ("on" / "off"), on by default.
 */
public final class DeathWaypoint {
    private static final File FILE = new File(MeteorClient.FOLDER, "death-waypoint.txt");
    private static Boolean on;

    private DeathWaypoint() {}

    public static boolean enabled() {
        if (on == null) {
            on = true;
            try {
                if (FILE.exists()) on = !Files.readString(FILE.toPath()).trim().equalsIgnoreCase("off");
            } catch (Exception ignored) {}
        }
        return on;
    }

    public static void set(boolean value) {
        on = value;
        try {
            FILE.getParentFile().mkdirs();
            Files.writeString(FILE.toPath(), value ? "on\n" : "off\n");
        } catch (Exception ignored) {}
    }
}
