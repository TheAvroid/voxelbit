/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.components.AbstractButton;
import net.minecraft.client.gui.components.AbstractSliderButton;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.Checkbox;
import net.minecraft.client.gui.components.CycleButton;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.client.gui.screens.inventory.AbstractContainerScreen;
import net.minecraft.client.resources.sounds.SimpleSoundInstance;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.sounds.SoundEvent;

import java.util.Set;

/**
 * voxelbit's UI cues in BitClient (user 2026-12-02: "add the ui sound effects too from voxelbit into this bitclient ui").
 * The files are voxelbit's own (game/sound/*.wav, the "UI Retro 8 Bit" pack) as OGG in assets/bitclient/sounds/ui/,
 * each with voxelbit's level baked in (yPanelSound's bases: open 0.385, close 0.359, hide 0.309, select 0.24,
 * accept 0.16; menu_open 0.313; the exit tune = death.wav 0.437). Mapping, as voxelbit's panel uses them:
 *   - a menu opening in game: OPEN (an inventory / container: MENU_OPEN, voxelbit's E grid); back to the game: HIDE;
 *   - a button that opens or picks something: SELECT; Done / Back / Cancel: BACK = the life-death sound
 *     (game/sound/life/hits/kill.wav, "Close Back Quit 13", at 0.0989 = ui_close's loudness; user 2026-12-02: "use the
 *     other sound for back, its similar. I belive its when a life dies");
 *   - a switch / checkbox / cycle turned on or changed: ACCEPT; turned off: CLOSE at 0.75 (voxelbit's switch-off);
 *   - QUIT GAME on the title screen: the EXIT tune, the game closing as it ends (voxelbit's beginQuit, 1.9 s).
 * No hover sound (voxelbit removed its own, 11-19).
 */
public final class VoxelbitSounds {
    public enum Cue {
        OPEN("ui.open"), CLOSE("ui.close"), BACK("ui.back"), HIDE("ui.hide"), SELECT("ui.select"), ACCEPT("ui.accept"), EXIT("ui.exit"), MENU_OPEN("ui.menu_open");

        final SoundEvent event;

        Cue(String id) {
            this.event = SoundEvent.createVariableRangeEvent(MeteorClient.identifier(id));
        }
    }

    /** The exit tune is silent from 1.86 s (voxelbit kQuitEndS 1.9). */
    public static final long EXIT_MS = 1900;

    private static final Set<String> CLOSING_KEYS = Set.of("gui.done", "gui.back", "gui.cancel", "gui.no", "menu.returnToGame", "gui.toTitle");

    private static long lastClickNanos;
    private static Screen lastScreen;
    private static boolean seenFirst;

    private VoxelbitSounds() {}

    public static void play(Cue cue) {
        play(cue, 1f);
    }

    /** Every BitClient cue's level, all of them at once (user 2026-12-02: "turn down the bitclients sound (all) by 25%"). */
    public static final float MASTER = 0.75f;

    public static void play(Cue cue, float volume) {
        Minecraft.getInstance().getSoundManager().play(SimpleSoundInstance.forUI(cue.event, 1f, volume * MASTER));
    }

    /** A vanilla widget's click (AbstractWidget.playDownSound): voxelbit's cue instead of the stone click. */
    public static void click(AbstractWidget widget) {
        lastClickNanos = System.nanoTime();
        if (widget instanceof Checkbox box) {
            // (the sound plays before the toggle: selected() is still the old state)
            if (box.selected()) play(Cue.CLOSE, 0.75f);
            else play(Cue.ACCEPT);
            return;
        }
        if (widget instanceof CycleButton<?> || widget instanceof AbstractSliderButton) {
            play(Cue.ACCEPT);
            return;
        }
        if (widget instanceof AbstractButton b && b.getMessage().getContents() instanceof TranslatableContents t && CLOSING_KEYS.contains(t.getKey())) {
            play(Cue.BACK);
            return;
        }
        play(Cue.SELECT);
    }

    /** Every frame (GuiRendererMixin): a menu opening over the game / closing back to it. */
    public static void tick() {
        Minecraft mc = Minecraft.getInstance();
        Screen now = mc.gui.screen();
        if (!seenFirst) { seenFirst = true; lastScreen = now; return; }
        if (now == lastScreen) return;
        boolean inGame = mc.level != null;
        boolean justClicked = System.nanoTime() - lastClickNanos < 150_000_000L; // (the button already made its sound)
        if (inGame && lastScreen == null && now != null) play(now instanceof AbstractContainerScreen<?> ? Cue.MENU_OPEN : Cue.OPEN);
        else if (inGame && lastScreen != null && now == null && !justClicked) play(Cue.HIDE);
        lastScreen = now;
    }

    /** QUIT GAME: the exit tune, then the game closes as it ends. */
    public static void quit() {
        play(Cue.EXIT);
        Thread t = new Thread(() -> {
            try { Thread.sleep(EXIT_MS); } catch (InterruptedException ignored) {}
            Minecraft mc = Minecraft.getInstance();
            mc.execute(mc::stop);
        }, "BitClient quit");
        t.setDaemon(true);
        t.start();
    }
}
