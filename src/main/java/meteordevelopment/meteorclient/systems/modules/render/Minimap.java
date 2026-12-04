/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.systems.modules.render;

import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.systems.modules.Categories;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.meteorclient.systems.modules.Modules;

import java.lang.reflect.Method;

/**
 * BitClient (user 2026-12-03: "put minimap in the modules and let me toggle it on and off"): Xaero's Minimap, on and off
 * from the module list. It flips the same setting Xaero's own "Toggle Minimap" key does (the current profile's
 * DISPLAY_MINIMAP, saved through Xaero's profile IO), so the two never disagree; a change made in Xaero's own settings is
 * picked up within a second (sync(), ticked from MeteorClient).
 *
 * Reached by reflection: Xaero is all-rights-reserved and not on the build path, and BitClient must still run without it.
 */
public class Minimap extends Module {
    private static boolean failed;
    private static Object manager, channel, option;
    private static Method getEffective, getCurrentProfile, profileSet, getProfileIO, ioSave;
    private static int syncTicks;

    public Minimap() {
        super(Categories.Render, "minimap", "Shows or hides Xaero's Minimap.");
        chatFeedback = false;
    }

    @Override
    public void onActivate() {
        if (!write(true)) warning("Xaero's Minimap is not installed.");
    }

    @Override
    public void onDeactivate() {
        write(false);
    }

    /** Once a second: if Xaero's minimap was switched some other way, the module follows it. */
    public static void sync() {
        if (failed || MeteorClient.mc.level == null || ++syncTicks < 20) return;
        syncTicks = 0;
        Boolean shown = read();
        if (shown == null) return;
        Minimap m = Modules.get().get(Minimap.class);
        if (m != null && m.isActive() != shown) m.toggle();   // toggle() writes the same value back: harmless
    }

    private static boolean bind() {
        if (manager != null) return true;
        if (failed) return false;
        try {
            ClassLoader cl = Minimap.class.getClassLoader();
            Class<?> hudMod = Class.forName("xaero.common.HudMod", false, cl);
            Object instance = hudMod.getField("INSTANCE").get(null);
            if (instance == null) return false;   // Xaero not initialised yet: try again later
            Class<?> channelClass = Class.forName("xaero.lib.common.config.channel.ConfigChannel", false, cl);
            Class<?> managerClass = Class.forName("xaero.lib.client.config.ClientConfigManager", false, cl);
            Class<?> optionClass = Class.forName("xaero.lib.common.config.option.ConfigOption", false, cl);
            Class<?> profileClass = Class.forName("xaero.lib.common.config.profile.ConfigProfile", false, cl);
            Class<?> ioClass = Class.forName("xaero.lib.common.config.profile.io.ConfigProfileManagerIO", false, cl);
            Class<?> optionsClass = Class.forName("xaero.hud.minimap.common.config.option.MinimapProfiledConfigOptions", false, cl);

            Object ch = hudMod.getMethod("getHudConfigs").invoke(instance);
            Object mgr = channelClass.getMethod("getClientConfigManager").invoke(ch);
            option = optionsClass.getField("DISPLAY_MINIMAP").get(null);
            getEffective = managerClass.getMethod("getEffective", optionClass);
            getCurrentProfile = managerClass.getMethod("getCurrentProfile");
            profileSet = profileClass.getMethod("set", optionClass, Object.class);
            getProfileIO = channelClass.getMethod("getClientConfigProfileIO");
            ioSave = ioClass.getMethod("save", profileClass);
            channel = ch;
            manager = mgr;
            return true;
        } catch (ClassNotFoundException e) {
            failed = true;   // no Xaero's Minimap
            return false;
        } catch (Throwable t) {
            failed = true;
            MeteorClient.LOG.warn("BitClient minimap: could not reach Xaero's settings", t);
            return false;
        }
    }

    private static Boolean read() {
        if (!bind()) return null;
        try {
            return (Boolean) getEffective.invoke(manager, option);
        } catch (Throwable t) {
            return null;
        }
    }

    private static boolean write(boolean shown) {
        if (!bind()) return false;
        try {
            Object profile = getCurrentProfile.invoke(manager);
            profileSet.invoke(profile, option, shown);
            ioSave.invoke(getProfileIO.invoke(channel), profile);
            return true;
        } catch (Throwable t) {
            MeteorClient.LOG.warn("BitClient minimap: could not switch Xaero's minimap", t);
            return false;
        }
    }
}
