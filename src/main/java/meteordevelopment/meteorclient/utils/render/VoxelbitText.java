/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.network.chat.FontDescription;
import net.minecraft.network.chat.Style;
import net.minecraft.util.FormattedCharSequence;

/**
 * BitClient: the MODERN TEXT in every menu (user 2026-12-02: "make all the text in all the UI's using the modern text. I
 * dont want the pixel text" -- "leave the text for the multiplayer motd whatever the font is").
 *
 * While a screen lays itself out or draws (Screen.init / extractRenderStateWithTooltipAndSubtitles -- VoxelbitScreenTextMixin
 * counts in and out), text in Minecraft's default font is Jost (the bitclient:jost font provider) for BOTH halves of the
 * job, so nothing is measured in one font and drawn in another:
 *   - MEASURING: Font's glyph lookup for the default font answers with Jost's (VoxelbitFontMixin) -- widths, wrapping,
 *     centring, text-box cursors;
 *   - DRAWING: each text the menu hands the GUI is re-styled to name Jost outright (VoxelbitTextStateMixin), because
 *     its glyphs are only looked up later, when the frame is drawn and this switch is off again.
 * Text with a font of its own (the enchanting table's runes...) is left alone; the HUD and the world are not menus.
 * The server list pauses it round each server's MOTD (VoxelbitServerEntryMixin).
 */
public final class VoxelbitText {
    public static final FontDescription JOST = new FontDescription.Resource(MeteorClient.identifier("jost"));

    private static int depth;
    private static boolean paused;

    private VoxelbitText() {}

    /** True while a menu is laying out or drawing its text (and not paused). */
    public static boolean on() {
        return depth > 0 && !paused;
    }

    public static void enter() {
        depth++;
    }

    public static void exit() {
        if (depth > 0) depth--;
    }

    public static void pause(boolean p) {
        paused = p;
    }

    /** Once a frame (VoxelbitUi.frame): a menu that threw half way through cannot leave the switch on. */
    public static void reset() {
        depth = 0;
        paused = false;
    }

    public static FontDescription font(FontDescription f) {
        return on() && FontDescription.DEFAULT.equals(f) ? JOST : f;
    }

    private static Style style(Style s) {
        return FontDescription.DEFAULT.equals(s.getFont()) ? s.withFont(JOST) : s;
    }

    /** The same characters, the default font named as Jost. */
    public static FormattedCharSequence jost(FormattedCharSequence text) {
        return sink -> text.accept((index, style, codepoint) -> sink.accept(index, style(style), codepoint));
    }
}
