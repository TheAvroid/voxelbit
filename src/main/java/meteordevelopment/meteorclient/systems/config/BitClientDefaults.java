/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.systems.config;

import com.mojang.blaze3d.platform.InputConstants;
import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.gui.GuiTheme;
import meteordevelopment.meteorclient.gui.GuiThemes;
import meteordevelopment.meteorclient.gui.themes.meteor.MeteorGuiTheme;
import meteordevelopment.meteorclient.renderer.Fonts;
import meteordevelopment.meteorclient.renderer.text.FontFace;
import meteordevelopment.meteorclient.renderer.text.FontFamily;
import meteordevelopment.meteorclient.renderer.text.FontInfo;
import meteordevelopment.meteorclient.settings.Setting;
import meteordevelopment.meteorclient.systems.hud.Hud;
import meteordevelopment.meteorclient.systems.hud.HudElement;
import meteordevelopment.meteorclient.systems.hud.elements.TextHud;
import meteordevelopment.meteorclient.utils.misc.input.KeyBinds;
import meteordevelopment.meteorclient.utils.player.ChatUtils;
import meteordevelopment.meteorclient.utils.render.color.SettingColor;
import net.minecraft.client.KeyMapping;

import java.io.File;
import java.io.IOException;

/**
 * BitClient look, applied ONCE per step to an existing config (new configs already default to it). Each step has its
 * own marker file in the bitclient folder, so it never runs again and later changes by the player stick.
 *   1: font = voxelbit's Jost Medium; FPS counter 25% larger.
 *   2: voxelbit red (#ff4040) instead of Meteor purple + dark glass backgrounds; GUI key = Left Ctrl; red chat prefix.
 *   3: the red goes -- voxelbit's LED colours instead (the pills draw the LED gradient themselves; single-colour
 *      accents = the LED's blue, slider knobs white like voxelbit's).
 */
public final class BitClientDefaults {
    private static final String MARKER = ".bitclient-defaults-1";
    private static boolean checked;

    private BitClientDefaults() {}

    @SuppressWarnings("unchecked")
    public static void applyOnce() {
        // Once per game run (a system property, so a live code swap of this method still runs its new steps once).
        if (System.getProperty("bitclient.defaults.v2") != null) return;
        System.setProperty("bitclient.defaults.v2", "1");
        checked = true;

        // -- step 1 --------------------------------------------------------------------------------------------------
        File marker1 = new File(MeteorClient.FOLDER, MARKER);
        if (!marker1.exists()) {
            FontFamily family = Fonts.getFamily(Fonts.BITCLIENT_FONT);
            FontFace face = family != null ? family.get(FontInfo.Type.Regular) : null;
            if (face != null) {
                Config.get().customFont.set(true);
                Config.get().font.set(face);
            }

            Hud hud = Hud.get();
            for (HudElement element : hud) {
                if (element instanceof TextHud text && text.text.get().contains("{fps}")) {
                    text.customScale.set(true);
                    text.scale.set(hud.getTextScale() * 1.25);
                }
            }
            try {
                MeteorClient.FOLDER.mkdirs();
                marker1.createNewFile();
            } catch (IOException e) {
                MeteorClient.LOG.warn("BitClient defaults: could not write {}", marker1, e);
            }
            MeteorClient.LOG.info("BitClient defaults 1 applied (font {}, FPS x1.25)", face != null ? face : "unchanged");
        }

        // -- step 2 --------------------------------------------------------------------------------------------------
        File marker2 = new File(MeteorClient.FOLDER, ".bitclient-defaults-2");
        if (!marker2.exists()) {
            GuiTheme theme = GuiThemes.get();
            if (theme instanceof MeteorGuiTheme) {
                String[] names = {
                    "accent", "checkbox",
                    "background", "hovered-background", "pressed-background", "module-background",
                    "slider-handle", "hovered-slider-handle", "pressed-slider-handle", "slider-left"
                };
                SettingColor[] colors = {
                    new SettingColor(255, 64, 64), new SettingColor(255, 64, 64),
                    new SettingColor(6, 6, 8, 204), new SettingColor(24, 24, 28, 214), new SettingColor(36, 36, 42, 224), new SettingColor(30, 30, 34, 220),
                    new SettingColor(255, 64, 64), new SettingColor(255, 96, 96), new SettingColor(255, 128, 128), new SettingColor(200, 40, 40)
                };
                for (int i = 0; i < names.length; i++) {
                    Setting<?> s = theme.settings.get(names[i]);
                    if (s != null && s.get() instanceof SettingColor) ((Setting<SettingColor>) s).set(colors[i]);
                }
            }

            KeyBinds.OPEN_GUI.setKey(InputConstants.getKey("key.keyboard.left.control"));
            KeyMapping.resetMapping();
            MeteorClient.mc.options.save();

            MeteorClient.ADDON.color.parse("255,64,64");
            ChatUtils.init();

            try {
                MeteorClient.FOLDER.mkdirs();
                marker2.createNewFile();
            } catch (IOException e) {
                MeteorClient.LOG.warn("BitClient defaults: could not write {}", marker2, e);
            }
            MeteorClient.LOG.info("BitClient defaults 2 applied (red theme, GUI key Left Ctrl)");
        }

        // -- step 3 --------------------------------------------------------------------------------------------------
        File marker3 = new File(MeteorClient.FOLDER, ".bitclient-defaults-3");
        if (!marker3.exists()) {
            GuiTheme theme = GuiThemes.get();
            if (theme instanceof MeteorGuiTheme) {
                String[] names = {"accent", "checkbox", "slider-left", "slider-handle", "hovered-slider-handle", "pressed-slider-handle"};
                SettingColor[] colors = {
                    new SettingColor(70, 150, 255), new SettingColor(70, 150, 255), new SettingColor(70, 150, 255),
                    new SettingColor(232, 234, 240), new SettingColor(248, 249, 252), new SettingColor(255, 255, 255)
                };
                for (int i = 0; i < names.length; i++) {
                    Setting<?> s = theme.settings.get(names[i]);
                    if (s != null && s.get() instanceof SettingColor) ((Setting<SettingColor>) s).set(colors[i]);
                }
            }

            MeteorClient.ADDON.color.parse("70,150,255");
            ChatUtils.init();

            try {
                MeteorClient.FOLDER.mkdirs();
                marker3.createNewFile();
            } catch (IOException e) {
                MeteorClient.LOG.warn("BitClient defaults: could not write {}", marker3, e);
            }
            MeteorClient.LOG.info("BitClient defaults 3 applied (LED colours instead of red)");
        }
    }

}
