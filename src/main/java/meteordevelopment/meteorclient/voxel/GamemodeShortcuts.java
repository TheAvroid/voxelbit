/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import net.fabricmc.fabric.api.client.command.v2.ClientCommands;
import net.fabricmc.fabric.api.client.command.v2.ClientCommandRegistrationCallback;
import net.minecraft.client.Minecraft;

/**
 * BitClient (user 2026-12-03: "change the command /gamemode survival to just /survival and /creative"): two client
 * commands that send the real one -- /survival -> /gamemode survival, /creative -> /gamemode creative. Client-side
 * (Fabric's client command API), so they tab-complete everywhere; the game mode change itself is still the server's
 * call (singleplayer: cheats on; a server: operator).
 */
public final class GamemodeShortcuts {
    private GamemodeShortcuts() {}

    public static void register() {
        ClientCommandRegistrationCallback.EVENT.register((dispatcher, registryAccess) -> {
            for (String mode : new String[] {"survival", "creative"}) {
                dispatcher.register(ClientCommands.literal(mode).executes(ctx -> {
                    var connection = Minecraft.getInstance().getConnection();
                    if (connection != null) connection.sendCommand("gamemode " + mode);
                    return 1;
                }));
            }
            BuildPlacer.registerSetCommand(dispatcher);   // /set <block> fills the stick's selection
        });
    }
}
