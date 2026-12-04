/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.misc.input;

import com.mojang.blaze3d.platform.InputConstants;
import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.KeyMapping;

public class KeyBinds {
    private static final KeyMapping.Category CATEGORY = KeyMapping.Category.register(MeteorClient.identifier("bitclient"));

    public static KeyMapping OPEN_GUI = new KeyMapping("key.bitclient.open-gui", InputConstants.Type.KEYBOARD, InputConstants.KEY_LCONTROL, CATEGORY);
    public static KeyMapping OPEN_COMMANDS = new KeyMapping("key.bitclient.open-commands", InputConstants.Type.KEYBOARD, InputConstants.KEY_PERIOD, CATEGORY);
    /** BitClient: voxelbit's HAND ITEM panel for the held stone pick (user 2026-12-02: "put it on the l keybind"). */
    public static KeyMapping HAND_ITEM = new KeyMapping("key.bitclient.hand-item", InputConstants.Type.KEYBOARD, InputConstants.KEY_L, CATEGORY);
    /** BitClient: B opens the BUILDS menu -- pick a schematic for a hologram, right click places it (BuildPlacer; user 2026-12-03). */
    public static KeyMapping PLACE_BUILD = new KeyMapping("key.bitclient.place-build", InputConstants.Type.KEYBOARD, InputConstants.KEY_B, CATEGORY);

    private KeyBinds() {
    }

    public static KeyMapping[] apply(KeyMapping[] binds) {
        // Add key binding
        KeyMapping[] newBinds = new KeyMapping[binds.length + 4];

        System.arraycopy(binds, 0, newBinds, 0, binds.length);
        newBinds[binds.length] = OPEN_GUI;
        newBinds[binds.length + 1] = OPEN_COMMANDS;
        newBinds[binds.length + 2] = HAND_ITEM;
        newBinds[binds.length + 3] = PLACE_BUILD;

        return newBinds;
    }
}
