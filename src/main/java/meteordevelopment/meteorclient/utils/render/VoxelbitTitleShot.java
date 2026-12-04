/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.utils.render;

import net.minecraft.client.Minecraft;
import net.minecraft.client.Screenshot;

import java.nio.file.Path;

/**
 * BitClient dev capture: launched with {@code -Dbitclient.titleShot=<file.png>}, the game opens with a hidden window
 * (VoxelbitShotWindowMixin), waits on the title screen until its fade-in is done, writes the frame to that file and quits.
 * Off (and free) otherwise.
 */
public final class VoxelbitTitleShot {
    public static final String PATH = System.getProperty("bitclient.titleShot");
    public static final boolean ACTIVE = PATH != null && !PATH.isBlank();

    private static long firstTitleNanos;
    private static boolean taken;

    private static boolean loadingTaken;

    private VoxelbitTitleShot() {}

    /** Called each loading-screen frame: one shot of it (Mojang's screen + the pill bar, MojangPillBar) once the bar is past 40 %. */
    public static void onLoadingFrame(float progress) {
        if (!ACTIVE || loadingTaken || progress < 0.4f) return;
        loadingTaken = true;
        Minecraft mc = Minecraft.getInstance();
        mc.execute(() -> Screenshot.takeScreenshot(mc.gameRenderer.mainRenderTarget(), img -> write(img, PATH.replace(".png", " loading.png"))));
    }

    /**
     * WORLD MODE ({@code -Dbitclient.worldShot=1} with titleShot): instead of the menus, a throwaway superflat creative
     * world in the test copy (never the user's saves); a cow, a calf, chickens (a rooster, a hen, a chick) summoned in front of the camera, the stone pickaxe in hand (NoAI,
     * so they hold still), a shot; a step back and a second shot; quit.
     */
    public static final boolean WORLD = ACTIVE && System.getProperty("bitclient.worldShot") != null;
    private static int worldFrames, worldStep;

    private static void server(String command) {
        Minecraft mc = Minecraft.getInstance();
        var server = mc.getSingleplayerServer();
        if (server == null || mc.player == null) return;
        var uuid = mc.player.getUUID();
        server.execute(() -> {
            var sp = server.getPlayerList().getPlayer(uuid);
            if (sp != null) server.getCommands().performPrefixedCommand(sp.createCommandSourceStack(), command);
        });
    }

    /** Every frame (GuiRendererMixin) in world mode: steps through the scene. */
    public static void onWorldFrame() {
        if (!WORLD) return;
        Minecraft mc = Minecraft.getInstance();
        if (mc.level == null || mc.player == null || (mc.gui.screen() != null && !(mc.gui.screen() instanceof meteordevelopment.meteorclient.voxel.HandItemScreen) && !(mc.gui.screen() instanceof net.minecraft.client.gui.screens.PauseScreen) && !(mc.gui.screen() instanceof net.minecraft.client.gui.screens.DeathScreen))) return;
        worldFrames++;
        switch (worldStep) {
            case 0 -> { if (worldFrames > 60) { worldStep++; worldFrames = 0;
                server("time set 6000");
                server("tp @s ~ ~ ~ 0 18");
                server("summon cow ~-1.5 ~ ~9 {NoAI:1b,Rotation:[90f,0f]}");   // (vanilla cow again)
                server("summon cow ~3.5 ~ ~6.5 {NoAI:1b,Age:-24000,Rotation:[-120f,0f]}");
                server("summon chicken ~-0.8 ~ ~3.4 {NoAI:1b,Rotation:[60f,0f],UUID:[I;1,2,3,4]}");   // (a rooster: UUID low bits 00)
                server("summon chicken ~0.6 ~ ~3.2 {NoAI:1b,Rotation:[-150f,0f],UUID:[I;1,2,3,5]}");  // (a hen)
                server("summon chicken ~0.1 ~ ~2.4 {NoAI:1b,Age:-24000,Rotation:[100f,0f]}");          // (a chick)
                server("item replace entity @s weapon.mainhand with stone_pickaxe");
                server("summon chicken ~1.5 ~ ~4.2 {NoAI:1b,Rotation:[200f,0f]}");
                server("summon chicken ~-2.4 ~ ~4.4 {NoAI:1b,Rotation:[30f,0f]}");
                server("summon cow ~7 ~ ~16");
                server("summon cod ~-3.5 ~1.2 ~5 {NoAI:1b,Rotation:[90f,0f]}");
                server("summon salmon ~4.5 ~1.2 ~11 {NoAI:1b,Rotation:[60f,0f]}");
            } }
            case 1 -> { if (worldFrames == 100) meteordevelopment.meteorclient.utils.player.ChatUtils.info("titleshot: the chat prefix");   // (shows the [bitclient] prefix in the shots)
                if (worldFrames > 150) { worldStep++; worldFrames = 0; shot(" animals"); } }
            case 2 -> { if (worldFrames > 30) { worldStep++; worldFrames = 0; server("tp @s ~ ~ ~-3 0 30");
                if (mc.getConnection() != null) mc.getConnection().sendCommand("survival"); } }   // (GamemodeShortcuts check)
            case 3 -> { if (worldFrames > 60) { worldStep++; worldFrames = 0; shot(" closer");
                meteordevelopment.meteorclient.MeteorClient.LOG.info("BitClient titleshot: game mode after /survival = {}", mc.gameMode == null ? "?" : mc.gameMode.getPlayerMode());
                if (mc.getConnection() != null) mc.getConnection().sendCommand("creative");
                mc.execute(() -> mc.gui.setScreen(new meteordevelopment.meteorclient.voxel.HandItemScreen(meteordevelopment.meteorclient.gui.GuiThemes.get()))); } }
            case 4 -> { if (worldFrames > 40) { worldStep++; worldFrames = 0;
                var sc = mc.gui.screen();
                meteordevelopment.meteorclient.MeteorClient.LOG.info("BitClient titleshot: hand panel screen = {} anim = {}", sc == null ? "null" : sc.getClass().getName(),
                    sc instanceof meteordevelopment.meteorclient.gui.WidgetScreen w ? w.animProgress : -1);
                pendingShot = " hand panel"; } }
            case 5 -> { if (worldFrames > 30) { worldStep++; worldFrames = 0;   // (the Esc game menu -- 25% smaller since 12-02)
                mc.execute(() -> mc.gui.setScreen(new net.minecraft.client.gui.screens.PauseScreen(true))); } }
            case 6 -> { if (worldFrames > 40) { worldStep++; worldFrames = 0; pendingShot = " pause menu"; } }
            case 7 -> { if (worldFrames > 30) { worldStep++; worldFrames = 0;   // (the death screen + its DEATH WAYPOINT box -- 12-02)
                mc.execute(() -> mc.gui.setScreen(new net.minecraft.client.gui.screens.DeathScreen(net.minecraft.network.chat.Component.literal("Steve fell from a high place"), false, mc.player))); } }
            case 8 -> { if (worldFrames > 60) { worldStep++; worldFrames = 0; pendingShot = " death screen"; } }
            case 9 -> { if (worldFrames > 30) { worldStep++; mc.execute(() -> { mc.disconnectFromWorld(net.minecraft.client.multiplayer.ClientLevel.DEFAULT_QUIT_MESSAGE); mc.stop(); }); } }
            default -> {}
        }
    }

    private static String pendingShot;

    /** End of the GUI pass (GuiRendererMixin), after Meteor's own GUI is drawn -- a shot of a Meteor screen (WidgetScreen). */
    public static void afterGui() {
        if (pendingShot == null) return;
        String suffix = pendingShot;
        pendingShot = null;
        Minecraft mc = Minecraft.getInstance();
        Screenshot.takeScreenshot(mc.gameRenderer.mainRenderTarget(), img -> write(img, PATH.replace(".png", suffix + ".png")));
    }

    private static void shot(String suffix) {
        Minecraft mc = Minecraft.getInstance();
        mc.execute(() -> Screenshot.takeScreenshot(mc.gameRenderer.mainRenderTarget(), img -> write(img, PATH.replace(".png", suffix + ".png"))));
    }

    private static void createTestWorld() {
        Minecraft mc = Minecraft.getInstance();
        var settings = new net.minecraft.world.level.LevelSettings("bitclient-test", net.minecraft.world.level.GameType.CREATIVE,
            net.minecraft.world.level.LevelSettings.DifficultySettings.DEFAULT, true, net.minecraft.world.level.WorldDataConfiguration.DEFAULT);
        mc.createWorldOpenFlows().createFreshLevel("bitclient-test-" + System.currentTimeMillis(), settings,
            new net.minecraft.world.level.levelgen.WorldOptions(1234L, false, false),
            net.minecraft.world.level.levelgen.presets.WorldPresets::createTestWorldDimensions, mc.gui.screen());
    }

    /** Called each title-screen frame (after the BitClient pass). */
    public static void onTitleFrame() {
        if (!ACTIVE || taken) return;
        if (WORLD) {
            if (firstTitleNanos == 0) firstTitleNanos = System.nanoTime();
            if (System.nanoTime() - firstTitleNanos < 3_000_000_000L) return;
            taken = true;
            createTestWorld();
            return;
        }
        long now = System.nanoTime();
        if (firstTitleNanos == 0) firstTitleNanos = now;
        // OPTIONS focused from 3.5 s, so the shot shows a circle's hover look (LED fill + its name under it)
        if (now - firstTitleNanos > 3_500_000_000L && Minecraft.getInstance().gui.screen() instanceof net.minecraft.client.gui.screens.TitleScreen t && t.getFocused() == null) {
            for (var c : t.children())
                if (c instanceof net.minecraft.client.gui.components.AbstractButton b && "menu.options".equals(VoxelbitTitleScreen.key(b))) t.setFocused(b);
        }
        if (now - firstTitleNanos < 5_000_000_000L) return; // (the widgets' 2 s fade-in, then the LEDs running)
        taken = true;

        Minecraft mc = Minecraft.getInstance();
        net.minecraft.client.gui.screens.Screen title = mc.gui.screen();
        // Next tick, before that frame draws: the main target still holds this whole frame. Then each menu in turn
        // (opened from the title, as a player would), 2 s to settle, its own shot; then quit.
        java.util.List<java.util.Map.Entry<String, java.util.function.Supplier<net.minecraft.client.gui.screens.Screen>>> menus = java.util.List.of(
            java.util.Map.entry("options", () -> new net.minecraft.client.gui.screens.options.OptionsScreen(title, mc.options)),
            java.util.Map.entry("sounds", () -> new net.minecraft.client.gui.screens.options.SoundOptionsScreen(title, mc.options)),
            java.util.Map.entry("singleplayer", () -> new net.minecraft.client.gui.screens.worldselection.SelectWorldScreen(title)),
            java.util.Map.entry("multiplayer", () -> new net.minecraft.client.gui.screens.multiplayer.JoinMultiplayerScreen(title)),
            java.util.Map.entry("message", () -> new net.minecraft.client.gui.screens.GenericMessageScreen(net.minecraft.network.chat.Component.translatable("selectWorld.resource_load"))),
            java.util.Map.entry("terrain", () -> new net.minecraft.client.gui.screens.LevelLoadingScreen(new net.minecraft.client.multiplayer.LevelLoadTracker(), net.minecraft.client.gui.screens.LevelLoadingScreen.Reason.OTHER))
        );
        mc.execute(() -> Screenshot.takeScreenshot(mc.gameRenderer.mainRenderTarget(), image -> {
            write(image, PATH);
            Thread t = new Thread(() -> {
                for (var menu : menus) {
                    mc.execute(() -> mc.gui.setScreen(menu.getValue().get()));
                    try { Thread.sleep(2500); } catch (InterruptedException ignored) {}
                    java.util.concurrent.CountDownLatch done = new java.util.concurrent.CountDownLatch(1);
                    mc.execute(() -> Screenshot.takeScreenshot(mc.gameRenderer.mainRenderTarget(), img -> {
                        write(img, PATH.replace(".png", " " + menu.getKey() + ".png"));
                        done.countDown();
                    }));
                    try { done.await(10, java.util.concurrent.TimeUnit.SECONDS); } catch (InterruptedException ignored) {}
                }
                mc.execute(mc::stop);
            }, "BitClient shot");
            t.setDaemon(true);
            t.start();
        }));
    }

    private static void write(com.mojang.blaze3d.platform.NativeImage image, String path) {
        try {
            image.writeToFile(Path.of(path));
        } catch (Exception e) {
            e.printStackTrace();
        } finally {
            image.close();
        }
    }
}
