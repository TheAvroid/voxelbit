/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient;

import meteordevelopment.meteorclient.addons.AddonManager;
import meteordevelopment.meteorclient.addons.MeteorAddon;
import meteordevelopment.meteorclient.events.meteor.KeyInputEvent;
import meteordevelopment.meteorclient.events.meteor.MouseClickEvent;
import meteordevelopment.meteorclient.events.world.TickEvent;
import meteordevelopment.meteorclient.gui.GuiThemes;
import meteordevelopment.meteorclient.gui.WidgetScreen;
import meteordevelopment.meteorclient.gui.tabs.Tabs;
import meteordevelopment.meteorclient.systems.Systems;
import meteordevelopment.meteorclient.systems.config.Config;
import meteordevelopment.meteorclient.systems.hud.screens.AddHudElementScreen;
import meteordevelopment.meteorclient.systems.hud.screens.HudEditorScreen;
import meteordevelopment.meteorclient.systems.hud.screens.HudElementPresetsScreen;
import meteordevelopment.meteorclient.systems.hud.screens.HudElementScreen;
import meteordevelopment.meteorclient.systems.modules.Categories;
import meteordevelopment.meteorclient.systems.modules.Modules;
import meteordevelopment.meteorclient.systems.modules.misc.DiscordPresence;
import meteordevelopment.meteorclient.utils.PostInit;
import meteordevelopment.meteorclient.utils.PreInit;
import meteordevelopment.meteorclient.utils.ReflectInit;
import meteordevelopment.meteorclient.utils.Utils;
import meteordevelopment.meteorclient.utils.misc.Version;
import meteordevelopment.meteorclient.utils.misc.input.KeyAction;
import meteordevelopment.meteorclient.utils.misc.input.KeyBinds;
import meteordevelopment.meteorclient.utils.network.OnlinePlayers;
import meteordevelopment.orbit.EventBus;
import meteordevelopment.orbit.EventHandler;
import meteordevelopment.orbit.IEventBus;
import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.loader.api.FabricLoader;
import net.fabricmc.loader.api.metadata.ModMetadata;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.screens.ChatScreen;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.resources.Identifier;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.spongepowered.asm.mixin.MixinEnvironment;

import java.io.File;
import java.lang.invoke.MethodHandles;

public class MeteorClient implements ClientModInitializer {
    public static final String MOD_ID = "bitclient";
    public static final ModMetadata MOD_META;
    public static final String NAME;
    public static final Version VERSION;
    public static final String BUILD_NUMBER;

    public static MeteorClient INSTANCE;
    public static MeteorAddon ADDON;

    public static Minecraft mc;
    public static final IEventBus EVENT_BUS = new EventBus();
    public static final File FOLDER = FabricLoader.getInstance().getGameDir().resolve(MOD_ID).toFile();
    public static final Logger LOG;

    static {
        MOD_META = FabricLoader.getInstance().getModContainer(MOD_ID).orElseThrow().getMetadata();

        NAME = MOD_META.getName();
        LOG = LoggerFactory.getLogger(NAME);

        String versionString = MOD_META.getVersion().getFriendlyString();
        if (versionString.contains("-")) versionString = versionString.split("-")[0];
        // When building and running through IntelliJ and not Gradle it doesn't replace the version so just use a dummy
        if (versionString.equals("${version}")) versionString = "0.0.0";

        VERSION = new Version(versionString);
        BUILD_NUMBER = MOD_META.getCustomValue(MeteorClient.MOD_ID + ":build_number").getAsString();
    }

    @Override
    public void onInitializeClient() {
        if (INSTANCE == null) {
            INSTANCE = this;
            return;
        }

        // Global minecraft client accessor
        mc = Minecraft.getInstance();

        if (FabricLoader.getInstance().isDevelopmentEnvironment()) {
            LOG.info("Force loading mixins");
            MixinEnvironment.getCurrentEnvironment().audit();
        }

        LOG.info("Initializing {}", NAME);

        // Pre-load
        if (!FOLDER.exists()) {
            FOLDER.getParentFile().mkdirs();
            FOLDER.mkdir();
            Systems.addPreLoadTask(() -> Modules.get().get(DiscordPresence.class).enable());
        }

        // Register addons
        AddonManager.init();

        // Register event handlers
        AddonManager.ADDONS.forEach(addon -> {
            try {
                EVENT_BUS.registerLambdaFactory(addon.getPackage(), (lookupInMethod, klass) -> (MethodHandles.Lookup) lookupInMethod.invoke(null, klass, MethodHandles.lookup()));
            } catch (AbstractMethodError e) {
                throw new RuntimeException("Addon \"%s\" is too old and cannot be ran.".formatted(addon.name), e);
            }
        });

        // Register init classes
        ReflectInit.registerPackages();

        // Pre init
        ReflectInit.init(PreInit.class);

        // Register module categories
        Categories.init();

        // Load systems
        Systems.init();

        // Subscribe after systems are loaded
        EVENT_BUS.subscribe(this);

        // Initialise addons
        AddonManager.ADDONS.forEach(MeteorAddon::onInitialize);

        // Sort modules after addons have added their own
        Modules.get().sortModules();

        // Load configs
        Systems.load();

        // Post init
        ReflectInit.init(PostInit.class);

        // Save on shutdown
        Runtime.getRuntime().addShutdownHook(new Thread(() -> {
            OnlinePlayers.leave();
            Systems.save();
            GuiThemes.save();
        }));
    }

    @EventHandler
    private void onTick(TickEvent.Post event) {
        meteordevelopment.meteorclient.systems.config.BitClientDefaults.applyOnce();
        meteordevelopment.meteorclient.utils.render.VoxelbitCursor.applyOnce();
        meteordevelopment.meteorclient.systems.modules.render.Minimap.sync();
        bitclientRemote();
        if (mc.player != null) meteordevelopment.meteorclient.voxel.BaritoneBits.tick();   // Baritone: safer defaults once, speed for the ETA
        meteordevelopment.meteorclient.voxel.CraftBot.tick();                                // /craft pickaxe -- the bot makes it from scratch
        if (mc.player != null) meteordevelopment.meteorclient.voxel.BuildPlacer.stickTick();   // Litematica tool HUD off; stick put away -> selection cleared

        if (mc.gui.screen() == null && mc.gui.overlay() == null && KeyBinds.OPEN_COMMANDS.consumeClick()) {
            mc.gui.setScreen(new ChatScreen(Config.get().prefix.get(), true));
        }
    }

    /**
     * BitClient REMOTE COMMANDS (user 2026-12-03: "can you trigger my in game person to build it ... from here"): a file
     * on this PC, .minecraft/bitclient/remote-command.txt, is read (then deleted) on the next tick in a world; each line
     * "#..." runs as a Baritone command, "/..." as a game command. Local file only -- nothing listens on the network.
     */
    private static void bitclientRemote() {
        if (mc.player == null || mc.getConnection() == null) return;
        java.nio.file.Path file = FOLDER.toPath().resolve("remote-command.txt"); // (FOLDER = .minecraft/bitclient)
        if (!java.nio.file.Files.exists(file)) return;
        java.util.List<String> lines;
        try {
            lines = java.nio.file.Files.readAllLines(file);
            java.nio.file.Files.delete(file);
        } catch (Exception e) {
            LOG.warn("BitClient remote command: could not read {}", file, e);
            return;
        }
        for (String raw : lines) {
            String line = raw.strip();
            if (line.isEmpty()) continue;
            LOG.info("BitClient remote command: {}", line);
            try {
                // as if typed (Meteor's macros' way): "/..." -> a command, "#..." -> chat, which Baritone takes
                if (line.startsWith("#") || line.startsWith("/")) meteordevelopment.meteorclient.utils.player.ChatUtils.sendPlayerMsg(line, true);
                else if (line.startsWith("!clear-life")) bitclientClearLife(line);
                else if (line.startsWith("!chickens")) bitclientChickens(line);
                else if (line.startsWith("!loose-chickens")) bitclientLooseChickens();
                else if (line.startsWith("!pods")) bitclientPods();
                else if (line.startsWith("!watch-chicks")) bitclientWatchChicks(line);
                else if (line.startsWith("!pod-chickens-off")) bitclientPodChickensOff(line);
            } catch (Throwable t) {
                LOG.warn("BitClient remote command failed: {}", line, t);
            }
        }
    }

    /**
     * "!clear-life x1 y1 z1 x2 y2 z2" (singleplayer only; user 2026-12-03: "remove all the life in my world besides hand
     * placed life"): on the integrated server, discards every mob (Mob: animals, monsters, horses...) in every
     * dimension EXCEPT those standing in the keep box (block coords, inclusive -- the hand-placed ones), then turns
     * natural mob spawning off (gamerule spawn_mobs false; spawn eggs still work). Players, items, armour stands,
     * item frames are not mobs and stay. Only loaded entities are reached.
     */
    /**
     * "!chickens N x y z [x y z ...]" (singleplayer; user 2026-12-03: "spawn 25 chickens in each of the pods"): N adult
     * chickens on top of each given block (a pod's white carpet: feet at y + 1/16, centred), spawned on the integrated
     * server like a /summon (works with cheats off).
     */
    private static void bitclientChickens(String line) {
        var server = mc.getSingleplayerServer();
        if (server == null || mc.level == null) return;
        String[] t = line.trim().split("\\s+");
        int n = Integer.parseInt(t[1]);
        var dimension = mc.level.dimension();
        server.execute(() -> {
            net.minecraft.server.level.ServerLevel level = server.getLevel(dimension);
            if (level == null) return;
            int spawned = 0, pods = 0;
            for (int i = 2; i + 2 < t.length; i += 3) {
                int x = Integer.parseInt(t[i]), y = Integer.parseInt(t[i + 1]), z = Integer.parseInt(t[i + 2]);
                pods++;
                for (int k = 0; k < n; k++) {
                    var chicken = net.minecraft.world.entity.EntityTypes.CHICKEN.create(level, net.minecraft.world.entity.EntitySpawnReason.COMMAND);
                    if (chicken == null) continue;
                    chicken.snapTo(x + 0.5, y + 0.0625, z + 0.5, level.getRandom().nextFloat() * 360f, 0f);
                    if (level.addFreshEntity(chicken)) spawned++;
                }
            }
            LOG.info("BitClient chickens: {} in {} pods", spawned, pods);
            int s2 = spawned, p2 = pods;
            mc.execute(() -> meteordevelopment.meteorclient.utils.player.ChatUtils.info("Spawned %d chickens in %d pods.", s2, p2));
        });
    }

    /**
     * "!loose-chickens" (singleplayer; user 2026-12-03: "kill all the chickens in the game that are not in their pods"):
     * a chicken is IN a pod when it stands on a white carpet with a hopper under it (the chicken chamber and the
     * cooking chamber of a cooker); every other loaded chicken, all dimensions, is discarded -- no feathers / meat left
     * on the ground.
     */
    private static void bitclientLooseChickens() {
        var server = mc.getSingleplayerServer();
        if (server == null) return;
        server.execute(() -> {
            int removed = 0, kept = 0;
            for (net.minecraft.server.level.ServerLevel level : server.getAllLevels()) {
                java.util.List<net.minecraft.world.entity.Entity> doomed = new java.util.ArrayList<>();
                for (net.minecraft.world.entity.Entity e : level.getAllEntities()) {
                    if (e.getType() != net.minecraft.world.entity.EntityTypes.CHICKEN) continue;
                    net.minecraft.core.BlockPos p = e.blockPosition();
                    boolean inPod = level.getBlockState(p).is(net.minecraft.world.level.block.Blocks.CARPET.white())
                        && level.getBlockState(p.below()).is(net.minecraft.world.level.block.Blocks.HOPPER);
                    if (inPod) kept++;
                    else doomed.add(e);
                }
                for (net.minecraft.world.entity.Entity e : doomed) e.discard();
                removed += doomed.size();
            }
            LOG.info("BitClient loose chickens: removed {} kept {} (in pods)", removed, kept);
            int r = removed, k = kept;
            mc.execute(() -> meteordevelopment.meteorclient.utils.player.ChatUtils.info("Removed %d chickens outside the pods; %d in pods kept.", r, k));
        });
    }

    /** "!pods": logs every block holding chickens (pos -> count, under-block, above-block) -- to find pods. */
    private static void bitclientPods() {
        var server = mc.getSingleplayerServer();
        if (server == null || mc.level == null) return;
        var dimension = mc.level.dimension();
        server.execute(() -> {
            net.minecraft.server.level.ServerLevel level = server.getLevel(dimension);
            if (level == null) return;
            java.util.Map<net.minecraft.core.BlockPos, Integer> at = new java.util.TreeMap<>();
            for (net.minecraft.world.entity.Entity e : level.getAllEntities())
                if (e.getType() == net.minecraft.world.entity.EntityTypes.CHICKEN) at.merge(e.blockPosition(), 1, Integer::sum);
            StringBuilder sb = new StringBuilder();
            for (var en : at.entrySet()) {
                net.minecraft.core.BlockPos p = en.getKey();
                sb.append("\n  ").append(p.getX()).append(' ').append(p.getY()).append(' ').append(p.getZ()).append(" = ").append(en.getValue())
                  .append("  on ").append(net.minecraft.core.registries.BuiltInRegistries.BLOCK.getKey(level.getBlockState(p).getBlock()).getPath())
                  .append(" / ").append(net.minecraft.core.registries.BuiltInRegistries.BLOCK.getKey(level.getBlockState(p.below()).getBlock()).getPath());
            }
            var pl = mc.player;
            LOG.info("BitClient pods (player {} {} {}):{}", pl == null ? 0 : (int) pl.getX(), pl == null ? 0 : (int) pl.getY(), pl == null ? 0 : (int) pl.getZ(), sb);
        });
    }

    /** "!pod-chickens-off x y z [x y z ...]": discards every chicken standing in those blocks (no drops). */
    private static void bitclientPodChickensOff(String line) {
        var server = mc.getSingleplayerServer();
        if (server == null || mc.level == null) return;
        String[] t = line.trim().split("\\s+");
        java.util.Set<net.minecraft.core.BlockPos> pods = new java.util.HashSet<>();
        for (int i = 1; i + 2 < t.length; i += 3) pods.add(new net.minecraft.core.BlockPos(Integer.parseInt(t[i]), Integer.parseInt(t[i + 1]), Integer.parseInt(t[i + 2])));
        var dimension = mc.level.dimension();
        server.execute(() -> {
            net.minecraft.server.level.ServerLevel level = server.getLevel(dimension);
            if (level == null) return;
            java.util.List<net.minecraft.world.entity.Entity> doomed = new java.util.ArrayList<>();
            for (net.minecraft.world.entity.Entity e : level.getAllEntities())
                if (e.getType() == net.minecraft.world.entity.EntityTypes.CHICKEN && pods.contains(e.blockPosition())) doomed.add(e);
            for (net.minecraft.world.entity.Entity e : doomed) e.discard();
            int n = doomed.size(), p = pods.size();
            LOG.info("BitClient pod chickens off: {} from {} pods", n, p);
            mc.execute(() -> meteordevelopment.meteorclient.utils.player.ChatUtils.info("Removed %d chickens from %d pods.", n, p));
        });
    }

    /**
     * "!watch-chicks SECONDS x1 y1 z1 x2 y2 z2" (singleplayer; user 2026-12-03: "observe the chicks in game... are
     * they dying [of cramming]"): every second, every chicken in the box is tracked; one that leaves the world is
     * logged with its removal reason, last damage type (cramming = "cramming"), baby or not, and the block it was in;
     * every 10 s the chickens per block (babies in brackets). Ends with a summary, also in chat.
     */
    private static void bitclientWatchChicks(String line) {
        var server = mc.getSingleplayerServer();
        if (server == null || mc.level == null) return;
        String[] t = line.trim().split("\\s+");
        int seconds = Integer.parseInt(t[1]);
        net.minecraft.world.phys.AABB box = new net.minecraft.world.phys.AABB(
            Math.min(Integer.parseInt(t[2]), Integer.parseInt(t[5])), Math.min(Integer.parseInt(t[3]), Integer.parseInt(t[6])), Math.min(Integer.parseInt(t[4]), Integer.parseInt(t[7])),
            Math.max(Integer.parseInt(t[2]), Integer.parseInt(t[5])) + 1, Math.max(Integer.parseInt(t[3]), Integer.parseInt(t[6])) + 1, Math.max(Integer.parseInt(t[4]), Integer.parseInt(t[7])) + 1);
        var dimension = mc.level.dimension();
        java.util.Map<java.util.UUID, net.minecraft.world.entity.LivingEntity> tracked = new java.util.HashMap<>();
        java.util.Map<java.util.UUID, net.minecraft.core.BlockPos> lastPos = new java.util.HashMap<>();
        java.util.Map<java.util.UUID, Boolean> lastBaby = new java.util.HashMap<>();
        java.util.Map<String, Integer> deaths = new java.util.TreeMap<>();
        java.util.Map<java.util.UUID, String> dyingCause = new java.util.concurrent.ConcurrentHashMap<>();
        Thread.ofVirtual().start(() -> {
            for (int sec = 0; sec <= seconds; sec++) {
                int s = sec;
                server.execute(() -> {
                    net.minecraft.server.level.ServerLevel level = server.getLevel(dimension);
                    if (level == null) return;
                    // dying (caught at once, while the damage is still known) or gone since the last look?
                    for (var it = tracked.entrySet().iterator(); it.hasNext(); ) {
                        var en = it.next();
                        var e = en.getValue();
                        if (!e.isRemoved() && !e.isDeadOrDying()) continue;
                        var src = e.getLastDamageSource();
                        String cause = src != null ? src.getMsgId() : dyingCause.get(en.getKey());
                        String why = (e.isRemoved() ? String.valueOf(e.getRemovalReason()) : "DIED") + (cause == null ? "" : " by " + cause);
                        boolean baby = lastBaby.getOrDefault(en.getKey(), false);
                        deaths.merge((baby ? "chick " : "adult ") + why, 1, Integer::sum);
                        LOG.info("BitClient watch t={}s: {} at {} gone -- {}", s, baby ? "CHICK" : "adult", lastPos.get(en.getKey()).toShortString(), why);
                        it.remove();
                    }
                    java.util.Map<net.minecraft.core.BlockPos, int[]> per = new java.util.TreeMap<>();
                    for (var e : level.getEntitiesOfClass(net.minecraft.world.entity.animal.chicken.Chicken.class, box)) {
                        tracked.putIfAbsent(e.getUUID(), e);
                        lastPos.put(e.getUUID(), e.blockPosition());
                        lastBaby.put(e.getUUID(), e.isBaby());
                        int[] c = per.computeIfAbsent(e.blockPosition(), k -> new int[2]);
                        c[0]++;
                        if (e.isBaby()) c[1]++;
                    }
                    if (s % 10 == 0) {
                        StringBuilder sb = new StringBuilder();
                        per.forEach((p, c) -> sb.append("  ").append(p.getX()).append(',').append(p.getY()).append(',').append(p.getZ()).append('=').append(c[0]).append('(').append(c[1]).append(')'));
                        LOG.info("BitClient watch t={}s:{}", s, sb);
                    }
                    if (s == seconds) {
                        LOG.info("BitClient watch done ({} s): {}", seconds, deaths.isEmpty() ? "nothing died" : deaths);
                        mc.execute(() -> meteordevelopment.meteorclient.utils.player.ChatUtils.info("Watched the pods %d s: %s.", seconds, deaths.isEmpty() ? "nothing died" : deaths));
                    }
                });
                try { Thread.sleep(1000); } catch (InterruptedException ex) { return; }
            }
        });
        // and between those, 4 looks a second at who is dying (the damage type is only kept 2 s)
        Thread.ofVirtual().start(() -> {
            for (int q = 0; q < seconds * 4; q++) {
                server.execute(() -> {
                    for (var en : tracked.entrySet()) {
                        var e = en.getValue();
                        if (e.isDeadOrDying() && !e.isRemoved() && e.getLastDamageSource() != null)
                            dyingCause.putIfAbsent(en.getKey(), e.getLastDamageSource().getMsgId());
                    }
                });
                try { Thread.sleep(250); } catch (InterruptedException ex) { return; }
            }
        });
    }

    private static void bitclientClearLife(String line) {
        var server = mc.getSingleplayerServer();
        if (server == null) {
            LOG.warn("BitClient clear-life: singleplayer only");
            return;
        }
        String[] t = line.trim().split("\\s+");
        int[] k = new int[6];
        for (int i = 0; i < 6; i++) k[i] = Integer.parseInt(t[i + 1]);
        int x1 = Math.min(k[0], k[3]), y1 = Math.min(k[1], k[4]), z1 = Math.min(k[2], k[5]);
        int x2 = Math.max(k[0], k[3]), y2 = Math.max(k[1], k[4]), z2 = Math.max(k[2], k[5]);
        server.execute(() -> {
            java.util.Map<String, Integer> removed = new java.util.TreeMap<>(), kept = new java.util.TreeMap<>();
            for (net.minecraft.server.level.ServerLevel level : server.getAllLevels()) {
                java.util.List<net.minecraft.world.entity.Entity> doomed = new java.util.ArrayList<>();
                for (net.minecraft.world.entity.Entity e : level.getAllEntities()) {
                    if (!(e instanceof net.minecraft.world.entity.Mob)) continue;
                    String type = net.minecraft.world.entity.EntityType.getKey(e.getType()).getPath();
                    net.minecraft.core.BlockPos p = e.blockPosition();
                    boolean keep = level.dimension() == net.minecraft.world.level.Level.OVERWORLD
                        && p.getX() >= x1 && p.getX() <= x2 && p.getY() >= y1 && p.getY() <= y2 && p.getZ() >= z1 && p.getZ() <= z2;
                    if (keep) kept.merge(type, 1, Integer::sum);
                    else { doomed.add(e); removed.merge(type, 1, Integer::sum); }
                }
                for (net.minecraft.world.entity.Entity e : doomed) e.discard();
            }
            server.getGameRules().set(net.minecraft.world.level.gamerules.GameRules.SPAWN_MOBS, false, server);
            LOG.info("BitClient clear-life: removed {} kept {} spawn_mobs=false", removed, kept);
            mc.execute(() -> meteordevelopment.meteorclient.utils.player.ChatUtils.info("Cleared life: removed %s, kept %s. Natural mob spawning off.", removed, kept));
        });
    }

    @EventHandler
    private void onKey(KeyInputEvent event) {
        if (event.action == KeyAction.Press && KeyBinds.OPEN_GUI.matches(event.input)) {
            toggleGui();
        }
        // BitClient: L -- voxelbit's HAND ITEM panel (the held stone pick's pose); L again (or Esc) closes it. Taken
        // before vanilla sees it, so it does not also open the advancements (which share L until rebound).
        if (event.action == KeyAction.Press && KeyBinds.HAND_ITEM.matches(event.input)) {
            if (mc.gui.screen() instanceof meteordevelopment.meteorclient.voxel.HandItemScreen hand) {
                hand.onClose();
                event.cancel();
            } else if (mc.gui.screen() == null && mc.level != null) {
                mc.gui.setScreen(new meteordevelopment.meteorclient.voxel.HandItemScreen(GuiThemes.get()));
                event.cancel();
            }
        }
        // BitClient: B -- the BUILDS menu (every schematic; pick one for a hologram, right click places it); B again
        // closes it. Taken before vanilla sees it, so Xaero's "new waypoint" (also B) does not open as well.
        if (event.action == KeyAction.Press && KeyBinds.PLACE_BUILD.matches(event.input)) {
            if (mc.gui.screen() instanceof meteordevelopment.meteorclient.voxel.BuildMenuScreen menu) {
                menu.onClose();
                event.cancel();
            } else if (mc.gui.screen() == null && mc.level != null) {
                mc.gui.setScreen(new meteordevelopment.meteorclient.voxel.BuildMenuScreen(GuiThemes.get()));
                event.cancel();
            }
        }
        // BitClient: Delete clears Litematica's selected box (the stick's two corners) -- BuildPlacer.deleteSelection.
        if (event.action == KeyAction.Press && event.key() == com.mojang.blaze3d.platform.InputConstants.KEY_DELETE
            && mc.gui.screen() == null && mc.level != null && meteordevelopment.meteorclient.voxel.BuildPlacer.deleteSelection()) {
            event.cancel();
        }
        // BitClient: Ctrl+Z takes the last build placement back (BuildPlacer.undo; user 2026-12-03).
        if (event.action == KeyAction.Press && event.key() == com.mojang.blaze3d.platform.InputConstants.KEY_Z
            && (event.modifiers() & 2) != 0 /* GLFW_MOD_CONTROL */ && mc.gui.screen() == null && mc.level != null) {
            meteordevelopment.meteorclient.voxel.BuildPlacer.undo();
            event.cancel();
        }
        // BitClient: Esc puts a build's hologram away (instead of pausing).
        if (event.action == KeyAction.Press && event.key() == com.mojang.blaze3d.platform.InputConstants.KEY_ESCAPE
            && mc.gui.screen() == null && meteordevelopment.meteorclient.voxel.BuildPlacer.active()) {
            meteordevelopment.meteorclient.voxel.BuildPlacer.cancel();
            event.cancel();
        }
    }

    // BitClient: a build's hologram -- drawn where you look, the wheel lifts it, right click places it (BuildPlacer).
    @EventHandler
    private void onRender3D(meteordevelopment.meteorclient.events.render.Render3DEvent event) {
        meteordevelopment.meteorclient.voxel.BuildPlacer.render(event);
    }

    // BitClient: Baritone's status line while it walks -- goal, distance, time left (BaritoneBits)
    @EventHandler
    private void onRender2D(meteordevelopment.meteorclient.events.render.Render2DEvent event) {
        meteordevelopment.meteorclient.voxel.BaritoneBits.render(event.graphics, event.screenWidth, event.screenHeight);
    }

    @EventHandler
    private void onMouseScroll(meteordevelopment.meteorclient.events.meteor.MouseScrollEvent event) {
        if (mc.gui.screen() == null && mc.level != null && meteordevelopment.meteorclient.voxel.BuildPlacer.active()) {
            meteordevelopment.meteorclient.voxel.BuildPlacer.scroll(event.value);
            event.cancel();   // not the hotbar
        }
    }

    @EventHandler
    private void onMouseClick(MouseClickEvent event) {
        if (event.action == KeyAction.Press && KeyBinds.OPEN_GUI.matchesMouse(event.click)) {
            toggleGui();
        }
        // BitClient: right click with a STICK sets Litematica's selection corners, 1 then 2 (BuildPlacer.stickCorner);
        // it wins over the hologram's right click.
        if (event.button() == com.mojang.blaze3d.platform.InputConstants.MOUSE_BUTTON_RIGHT && mc.gui.screen() == null
            && mc.level != null && mc.player != null && mc.player.getMainHandItem().is(net.minecraft.world.item.Items.STICK)) {
            if (event.action == KeyAction.Press && meteordevelopment.meteorclient.voxel.BuildPlacer.stickCorner()) event.cancel();
            return;
        }
        // BitClient: right click puts the build's hologram down (and does not also use the held item).
        if (event.button() == com.mojang.blaze3d.platform.InputConstants.MOUSE_BUTTON_RIGHT && mc.gui.screen() == null && mc.level != null
            && meteordevelopment.meteorclient.voxel.BuildPlacer.active()) {
            if (event.action == KeyAction.Press) meteordevelopment.meteorclient.voxel.BuildPlacer.place();
            event.cancel();
        }
    }

    private void toggleGui() {
        if (Utils.canCloseGui()) mc.gui.screen().onClose();
        else if (Utils.canOpenGui()) Tabs.get().getFirst().openScreen(GuiThemes.get());
    }

    // Hide HUD

    public static boolean shouldHideHud() {
        if (!GuiThemes.get().hideHUD()) return false;

        Screen screen = mc.gui.screen();
        if (!(screen instanceof WidgetScreen)) return false;

        return !(screen instanceof HudEditorScreen)
            && !(screen instanceof AddHudElementScreen)
            && !(screen instanceof HudElementScreen)
            && !(screen instanceof HudElementPresetsScreen);
    }

    public static Identifier identifier(String path) {
        return Identifier.fromNamespaceAndPath(MeteorClient.MOD_ID, path);
    }
}
