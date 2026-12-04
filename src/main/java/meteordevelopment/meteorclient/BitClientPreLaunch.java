/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient;

import meteordevelopment.meteorclient.utils.render.MangoFrames;
import net.fabricmc.loader.api.entrypoint.PreLaunchEntrypoint;

/**
 * BitClient: runs as the game launches, before any Minecraft class loads. Starts decoding the menu background (the
 * mango, MangoFrames) during Mojang's loading screen, so the room and the drop's first frames are waiting when the title
 * screen first draws (MangoFrames is plain Java -- nothing here may touch a Minecraft class this early). (Until 2026-12-03
 * this started the BitClient loading video, AppleVideoDecoder; the loading screen is Mojang's own again.)
 */
public class BitClientPreLaunch implements PreLaunchEntrypoint {
    @Override
    public void onPreLaunch() {
        MangoFrames.startAtLaunch();   // (menu background; the loading screen is Mojang's again since 2026-12-03)
    }
}
