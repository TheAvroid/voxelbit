/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.systems.modules.render;

import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.events.game.GameJoinedEvent;
import meteordevelopment.meteorclient.events.game.GameLeftEvent;
import meteordevelopment.meteorclient.events.world.BlockUpdateEvent;
import meteordevelopment.meteorclient.events.world.TickEvent;
import meteordevelopment.meteorclient.mixin.MinecraftServerAccessor;
import meteordevelopment.meteorclient.settings.BoolSetting;
import meteordevelopment.meteorclient.settings.IntSetting;
import meteordevelopment.meteorclient.settings.Setting;
import meteordevelopment.meteorclient.settings.SettingGroup;
import meteordevelopment.meteorclient.settings.StringSetting;
import meteordevelopment.meteorclient.systems.modules.Categories;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.orbit.EventHandler;
import net.minecraft.core.BlockPos;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.block.state.properties.Property;

import java.io.BufferedOutputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * BitClient: the world round you, drawn by voxelbit's engine (user 2026-12-02: "do voxelbits engine as minecrafts renderer" ->
 * "do 1" -> "make the voxelbit view the default when going into my singeplayer world machines" -> "keep it updated").
 *
 * The loaded blocks round the player -- any world, a server's too -- are written to &lt;folder&gt;/live.vbmc, vbrender's
 * mc2vb.py builds them into a voxelbit level from Minecraft's own models and textures (one fixed palette), and voxelbit's
 * renderer opens on it in its own window: path traced, DLSS, frame generation.
 *   - AUTO: entering a singleplayer world named in "auto-worlds" (its save folder; default machines) opens it by itself.
 *   - LIVE: while the view is open, a block changed in its area is written again (at most every few seconds) and the engine
 *     copy (bitclient/vbengine, V2_LEVEL_WATCH) redraws it in place; walking near the area's edge centres it on you again.
 *   - Leaving the world closes the view. Turning the module on opens it, or brings it to where you are.
 * Voxelbit itself is left alone: the renderer is the separate engine copy (or voxelbit's release exe, only run), its saves in
 * &lt;folder&gt;/save -- see vbrender/mc.bat. Only the process this module started is ever closed.
 */
public class VoxelbitView extends Module {
    private final SettingGroup sgGeneral = settings.getDefaultGroup();

    private final Setting<Boolean> auto = sgGeneral.add(new BoolSetting.Builder()
        .name("auto-open")
        .description("Opens the voxelbit view by itself when you enter one of the auto worlds.")
        .defaultValue(true)
        .build()
    );

    private final Setting<String> autoWorlds = sgGeneral.add(new StringSetting.Builder()
        .name("auto-worlds")
        .description("Singleplayer worlds (save folder names, comma separated) that open in voxelbit's view.")
        .defaultValue("machines")
        .build()
    );

    private final Setting<Boolean> live = sgGeneral.add(new BoolSetting.Builder()
        .name("live")
        .description("Keeps the view updated: a changed block redraws it, walking near its edge recentres it.")
        .defaultValue(true)
        .build()
    );

    private final Setting<Integer> every = sgGeneral.add(new IntSetting.Builder()
        .name("update-seconds")
        .description("At most one live update in this many seconds.")
        .defaultValue(3)
        .min(1)
        .max(30)
        .sliderRange(1, 30)
        .build()
    );

    private final Setting<Integer> radius = sgGeneral.add(new IntSetting.Builder()
        .name("radius")
        .description("Blocks taken round you, each way.")
        .defaultValue(40)
        .min(8)
        .max(40)
        .sliderRange(8, 40)
        .build()
    );

    private final Setting<Integer> below = sgGeneral.add(new IntSetting.Builder()
        .name("below")
        .description("Blocks taken under your feet (below + above is at most 51: a voxelbit level is 512 voxels tall).")
        .defaultValue(16)
        .min(1)
        .max(50)
        .sliderRange(1, 50)
        .build()
    );

    private final Setting<Integer> above = sgGeneral.add(new IntSetting.Builder()
        .name("above")
        .description("Blocks taken over your feet.")
        .defaultValue(34)
        .min(1)
        .max(50)
        .sliderRange(1, 50)
        .build()
    );

    private final Setting<String> folder = sgGeneral.add(new StringSetting.Builder()
        .name("folder")
        .description("vbrender's folder (mc2vb.py), inside voxelbit's data root C:/voxelbit.")
        .defaultValue("C:/voxelbit/bitclient/vbrender")
        .build()
    );

    private static final String ROOT = "C:/voxelbit";
    private static final String ENGINE_COPY = "C:/voxelbit/bitclient/vbengine/engine/build/bin/Release/v1.exe";
    private static final String ENGINE_VOXELBIT = "C:/voxelbit/engine/build/bin/Release/v1.exe";
    private static final boolean OFF = true;   // (the voxelbit view taken out of BitClient, user 2026-12-02 -- see Modules.initRender)
    private static final int EDGE = 8;   // blocks from the area's side that recentre it

    private static Process engine;   // the renderer this module opened -- the only one it ever closes
    private final AtomicBoolean converting = new AtomicBoolean(false);
    private volatile boolean again;  // (a change came while a conversion ran: one more after it)
    private int x0, y0, z0, w, h;    // the area shown -- fixed between recentres, so a live update keeps its place
    private boolean haveArea, dirty;
    private int autoWait = -1, sinceUpdate;

    public VoxelbitView() {
        super(Categories.Render, "voxelbit-view", "Opens the world round you in voxelbit's path-traced engine (DLSS, frame generation).");
        MeteorClient.EVENT_BUS.subscribe(new Listener());   // (always: auto-open and live updates do not need the module on)
    }

    @Override
    public void onActivate() {
        if (mc.level == null || mc.player == null) error("Join a world first.");
        else show(true);
        toggle();   // (a one-shot: on again to open it, or to bring it to where you are)
    }

    private boolean engineOpen() {
        return engine != null && engine.isAlive();
    }

    /** centre the area on the player and write it; open the renderer if it is not already open */
    private void show(boolean say) {
        centre();
        try {
            int n = snapshot();
            if (say) info("Snapshot: %d blocks round you -- voxelbit is %s.", n, engineOpen() ? "redrawing" : "opening");
            convert(!engineOpen());
        } catch (Exception e) {
            error("Snapshot failed: %s", e.toString());
        }
    }

    private void centre() {
        BlockPos p = mc.player.blockPosition();
        int r = radius.get(), dn = below.get(), up = Math.max(1, Math.min(above.get(), 51 - dn));
        x0 = p.getX() - r;
        y0 = p.getY() - dn;
        z0 = p.getZ() - r;
        w = 2 * r;
        h = dn + up;
        haveArea = true;
    }

    /** the area: magic, origin, size, the player, the palette of state strings, then a short a block */
    private int snapshot() throws Exception {
        File out = new File(folder.get(), "live.vbmc");
        Map<String, Integer> index = new HashMap<>();
        List<String> pal = new ArrayList<>();
        pal.add("minecraft:air");
        index.put("minecraft:air", 0);
        short[] ids = new short[w * h * w];
        BlockPos.MutableBlockPos m = new BlockPos.MutableBlockPos();
        int n = 0;
        for (int x = 0; x < w; x++)
            for (int y = 0; y < h; y++)
                for (int z = 0; z < w; z++) {
                    BlockState s = mc.level.getBlockState(m.set(x0 + x, y0 + y, z0 + z));
                    if (s.isAir()) continue;
                    String k = key(s);
                    Integer id = index.get(k);
                    if (id == null) {
                        id = pal.size();
                        pal.add(k);
                        index.put(k, id);
                    }
                    ids[(x * h + y) * w + z] = (short) (int) id;
                    n++;
                }
        out.getParentFile().mkdirs();
        File part = new File(out.getPath() + ".part");
        try (DataOutputStream d = new DataOutputStream(new BufferedOutputStream(new FileOutputStream(part)))) {
            d.writeBytes("VBMC");
            d.writeInt(1);
            d.writeInt(x0); d.writeInt(y0); d.writeInt(z0);
            d.writeInt(w); d.writeInt(h);
            d.writeDouble(mc.player.getX()); d.writeDouble(mc.player.getY()); d.writeDouble(mc.player.getZ());
            d.writeFloat(mc.player.getYRot()); d.writeFloat(mc.player.getXRot());
            d.writeInt(pal.size());
            for (String s : pal) {
                byte[] b = s.getBytes(StandardCharsets.UTF_8);
                d.writeShort(b.length);
                d.write(b);
            }
            for (short v : ids) d.writeShort(v);
        }
        java.nio.file.Files.move(part.toPath(), out.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        dirty = false;
        sinceUpdate = 0;
        return n;
    }

    /** "minecraft:oak_stairs[facing=east,half=bottom,...]" */
    private static String key(BlockState s) {
        StringBuilder b = new StringBuilder(BuiltInRegistries.BLOCK.getKey(s.getBlock()).toString());
        boolean first = true;
        for (Property<?> prop : s.getProperties()) {
            b.append(first ? '[' : ',').append(prop.getName()).append('=').append(value(s, prop));
            first = false;
        }
        if (!first) b.append(']');
        return b.toString();
    }

    private static <T extends Comparable<T>> String value(BlockState s, Property<T> p) {
        return p.getName(s.getValue(p));
    }

    /** off the game's thread: build the level from live.vbmc; open the renderer on it the first time (later: it redraws itself) */
    private void convert(boolean launch) {
        if (!converting.compareAndSet(false, true)) {
            again = true;
            return;
        }
        File dir = new File(folder.get());
        Thread t = new Thread(() -> {
            try {
                do {
                    again = false;
                    File vox = new File(dir, "mc_live.vox");
                    Process conv = new ProcessBuilder("py", "-3.13", new File(dir, "mc2vb.py").getPath(), "--dump",
                        new File(dir, "live.vbmc").getPath(), "--out", vox.getPath())
                        .directory(dir).redirectErrorStream(true).redirectOutput(new File(dir, "convert.log")).start();
                    if (conv.waitFor() != 0) {
                        mc.execute(() -> error("The conversion failed -- see %s", new File(dir, "convert.log").getPath()));
                        return;
                    }
                    if (launch && !engineOpen()) open(dir, vox);
                } while (again);
            } catch (Exception e) {
                mc.execute(() -> error("voxelbit could not open: %s", e.toString()));
            } finally {
                converting.set(false);
            }
        }, "BitClient voxelbit-view");
        t.setDaemon(true);
        t.start();
    }

    private static synchronized void open(File dir, File vox) throws Exception {
        if (engine != null && engine.isAlive()) return;
        File save = new File(dir, "save");
        save.mkdirs();
        String exe = new File(ENGINE_COPY).exists() ? ENGINE_COPY : ENGINE_VOXELBIT;   // (the copy redraws live; voxelbit's only snapshots)
        String rel = Path.of(ROOT).relativize(vox.toPath().toAbsolutePath()).toString().replace('\\', '/');
        ProcessBuilder pb = new ProcessBuilder(exe, "--windowed", "--loading-window", "--no-clip", "--no-dome", "--level",
            "--level-no-guns", "--no-wind", "--time", "12")
            .directory(new File(exe).getParentFile()).redirectErrorStream(true).redirectOutput(new File(dir, "engine.log"));
        pb.environment().put("LOCALAPPDATA", save.getPath());
        pb.environment().put("VOXELBIT_DATA", ROOT);
        pb.environment().put("VOXELBIT_HOME", ROOT);
        pb.environment().put("V2_LEVEL_VOX", rel);
        pb.environment().put("V2_LEVEL_WATCH", "1");
        engine = pb.start();
    }

    private static synchronized void close() {
        if (engine != null && engine.isAlive()) engine.destroy();   // (ours only)
        engine = null;
    }

    private String worldId() {
        try {
            if (!mc.isLocalServer() || mc.getSingleplayerServer() == null) return "";
            return ((MinecraftServerAccessor) mc.getSingleplayerServer()).meteor$getStorageSource().getLevelId();
        } catch (Exception e) {
            return "";
        }
    }

    private boolean autoWorld() {
        String id = worldId().toLowerCase(Locale.ROOT);
        if (id.isEmpty()) return false;
        for (String s : autoWorlds.get().split(","))
            if (s.trim().toLowerCase(Locale.ROOT).equals(id)) return true;
        return false;
    }

    /** subscribed for good -- the module itself is a one-shot */
    private class Listener {
        @EventHandler
        private void onJoined(GameJoinedEvent event) {
            if (OFF) return;   // (switched off -- user 2026-12-02: "just restore the minecraft client to its regular shaders it had before")
            haveArea = false;
            autoWait = auto.get() && autoWorld() ? 60 : -1;   // (3 s: the chunks round you loaded first)
        }

        @EventHandler
        private void onLeft(GameLeftEvent event) {
            autoWait = -1;
            haveArea = false;
            close();
        }

        @EventHandler
        private void onBlock(BlockUpdateEvent event) {
            if (OFF) return;   // (switched off -- user 2026-12-02: "just restore the minecraft client to its regular shaders it had before")
            if (!haveArea || event.pos == null) return;
            int x = event.pos.getX() - x0, y = event.pos.getY() - y0, z = event.pos.getZ() - z0;
            if (x >= 0 && x < w && y >= 0 && y < h && z >= 0 && z < w) dirty = true;
        }

        @EventHandler
        private void onTick(TickEvent.Post event) {
            if (OFF) return;   // (switched off -- user 2026-12-02: "just restore the minecraft client to its regular shaders it had before")
            if (mc.level == null || mc.player == null) return;
            if (autoWait > 0 && --autoWait == 0) {
                autoWait = -1;
                if (!engineOpen()) {
                    info("voxelbit view: opening this world in voxelbit's engine.");
                    show(false);
                }
            }
            if (!live.get() || !haveArea || !engineOpen()) return;
            sinceUpdate++;
            if (sinceUpdate < every.get() * 20) return;
            BlockPos p = mc.player.blockPosition();
            int px = p.getX() - x0, pz = p.getZ() - z0;
            if (px < EDGE || pz < EDGE || px >= w - EDGE || pz >= w - EDGE) {   // (near the side: centred on you again)
                show(false);
                return;
            }
            if (dirty) {
                try {
                    snapshot();
                    convert(false);
                } catch (Exception e) {
                    dirty = false;
                }
            }
        }
    }
}
