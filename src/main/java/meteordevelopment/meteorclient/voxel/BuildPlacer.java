/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import com.mojang.blaze3d.platform.InputConstants;
import meteordevelopment.meteorclient.events.render.Render3DEvent;
import meteordevelopment.meteorclient.renderer.MeshBuilder;
import meteordevelopment.meteorclient.renderer.MeshRenderer;
import meteordevelopment.meteorclient.renderer.MeteorRenderPipelines;
import meteordevelopment.meteorclient.renderer.ShapeMode;
import meteordevelopment.meteorclient.utils.player.ChatUtils;
import meteordevelopment.meteorclient.utils.render.color.Color;
import net.minecraft.client.color.block.BlockTintSource;
import net.minecraft.client.model.geom.builders.UVPair;
import net.minecraft.client.renderer.block.dispatch.BlockStateModel;
import net.minecraft.client.renderer.block.dispatch.BlockStateModelPart;
import net.minecraft.client.renderer.texture.AbstractTexture;
import net.minecraft.client.resources.model.geometry.BakedQuad;
import net.minecraft.commands.arguments.blocks.BlockStateParser;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.HolderGetter;
import net.minecraft.core.registries.Registries;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.resources.Identifier;
import net.minecraft.nbt.ListTag;
import net.minecraft.nbt.NbtAccounter;
import net.minecraft.nbt.NbtIo;
import net.minecraft.nbt.NbtUtils;
import net.minecraft.server.level.ServerLevel;
import net.minecraft.util.ProblemReporter;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.storage.TagValueInput;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.util.RandomSource;
import net.minecraft.world.level.block.RenderShape;
import net.minecraft.world.level.block.Rotation;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.phys.BlockHitResult;
import net.minecraft.world.phys.AABB;
import net.minecraft.world.phys.HitResult;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.phys.shapes.VoxelShape;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;
import java.util.stream.Stream;

import org.joml.Vector3fc;

import static meteordevelopment.meteorclient.MeteorClient.mc;

/**
 * BitClient builds (user 2026-12-03): every Litematica schematic in schematics/ is a "build".
 *
 * <ul>
 *   <li>B opens the BUILDS menu ({@link BuildMenuScreen}; "when I press b, open up a menu that displays all the builds").</li>
 *   <li>Picking one shows it as a HOLOGRAM where you look ("it played a hologram in the world, 25% transparency"):
 *       every block's real textured model at 75% opacity, put down ONCE on the face under the crosshair
 *       (or 3 blocks ahead if you look at the sky), bottom-centre on that spot, turned to face you the way it faced
 *       the player who saved it (Metadata.BitClientFacing from tools/grab_build.py --facing; south when missing).</li>
 *   <li>The WHEEL pushes it a block a notch, Ctrl + the wheel ten, along the axis the crosshair points nearest
 *       ("have the scroll wheel adjust the schematic the direction the cursor is facing"; first up / down only, like
 *       voxelbit's [B] build mode).
 *       SHIFT + the wheel turns it a quarter a notch ("let me do shift + scroll to rotate the schematic").</li>
 *   <li>RIGHT CLICK places it ("I can press right click to place it down") and the hologram stays for the next one;
 *       CTRL+Z takes placements back, newest first (undo());
 *       Esc (or B, back to the menu) puts it away.</li>
 * </ul>
 *
 * The file is read once, when picked. Air in the schematic leaves the world alone. Singleplayer: set straight into the
 * integrated server's world. On a server: sent as /setblock commands (needs permission there), capped at MAX_COMMANDS.
 *
 * Reads the Litematica format itself (Version 1..7: Regions -> Position/Size/BlockStatePalette/BlockStates, entries
 * packed y-z-x and allowed to straddle two longs) -- no build or run dependency on Litematica.
 */
public final class BuildPlacer {
    /** "25% transparency" = 75% opaque. */
    private static final int HOLO_ALPHA = 191;
    private static final int MAX_COMMANDS = 512;
    private static final int MAX_UNDO = 50;
    /** Set without a replaced container spilling its items (they are kept for Ctrl+Z instead). */
    private static final int SET_FLAGS = Block.UPDATE_ALL | Block.UPDATE_SKIP_BLOCK_ENTITY_SIDEEFFECTS;
    private static java.util.Deque<Map.Entry<String, Runnable>> undo;

    private BuildPlacer() {}

    record Placed(BlockPos offset, BlockState state) {}

    /** One schematic in schematics/: the name the menu shows, its file, block count and size (for the menu). */
    public record Build(String name, Path file, int blocks, int sx, int sy, int sz) {}

    private record Loaded(String name, Direction builtFacing, List<Placed> blocks) {}

    private static Loaded active;
    /** The wheel's push, in blocks, along whichever axis the crosshair points nearest (user 2026-12-03). */
    private static BlockPos nudge = BlockPos.ZERO;
    /** Shift + the wheel: extra quarter turns clockwise on top of "faces you" (user 2026-12-03). */
    private static int turn;
    /**
     * Where it stays: set from the crosshair on the first frame after it is picked, then kept -- turning the camera
     * no longer drags it about (user 2026-12-03: "stop adjusting the schematic when the player turns the camera, keep
     * the schem in place"). The wheel / shift + the wheel still move and turn it from there. Null = not yet set.
     */
    private static BlockPos anchor;
    private static Direction anchorFacing;

    /** nudge, never null: a live-swapped new static field starts null (its initializer never runs). */
    private static BlockPos nudge() {
        if (nudge == null) nudge = BlockPos.ZERO;
        return nudge;
    }

    public static boolean active() {
        return active != null;
    }

    public static String activeName() {
        return active == null ? null : active.name();
    }

    public static void cancel() {
        active = null;
        nudge = BlockPos.ZERO;
        turn = 0;
        anchor = null;
    }

    private static Path dir() {
        return mc.gameDirectory.toPath().resolve("schematics");
    }

    /**
     * Every .litematic in schematics/, by the name saved in it (Metadata.Name, else the file name). Two files with the
     * same name (cobblestone2.litematic is Baritone's space-free copy of "cobblestone 2") show once: the file named
     * after the build wins.
     */
    public static List<Build> list() {
        Map<String, Build> byName = new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
        Path dir = dir();
        if (!Files.isDirectory(dir)) return List.of();
        try (Stream<Path> files = Files.list(dir)) {
            for (Path f : files.filter(p -> p.getFileName().toString().toLowerCase(Locale.ROOT).endsWith(".litematic")).sorted().toList()) {
                String stem = f.getFileName().toString();
                stem = stem.substring(0, stem.length() - ".litematic".length());
                String name = stem;
                int blocks = 0, sx = 0, sy = 0, sz = 0;
                try {
                    CompoundTag meta = NbtIo.readCompressed(f, NbtAccounter.unlimitedHeap()).getCompoundOrEmpty("Metadata");
                    String saved = meta.getStringOr("Name", "").strip();
                    if (!saved.isEmpty()) name = saved;
                    blocks = meta.getIntOr("TotalBlocks", 0);
                    CompoundTag size = meta.getCompoundOrEmpty("EnclosingSize");
                    sx = Math.abs(size.getIntOr("x", 0)); sy = Math.abs(size.getIntOr("y", 0)); sz = Math.abs(size.getIntOr("z", 0));
                } catch (Exception e) {
                    continue;   // not a readable schematic
                }
                Build b = new Build(name, f, blocks, sx, sy, sz);
                Build had = byName.get(name);
                if (had == null || (!stemOf(had).equalsIgnoreCase(name) && stem.equalsIgnoreCase(name))) byName.put(name, b);
            }
        } catch (Exception e) {
            ChatUtils.error("Could not list schematics/: %s", e.getMessage());
        }
        return new ArrayList<>(byName.values());
    }

    private static String stemOf(Build b) {
        String n = b.file().getFileName().toString();
        return n.substring(0, n.length() - ".litematic".length());
    }

    /** Pick a build: its hologram follows the crosshair from now on. */
    public static void select(Build build) {
        if (mc.level == null) return;
        try {
            CompoundTag root = NbtIo.readCompressed(build.file(), NbtAccounter.unlimitedHeap());
            List<Placed> blocks = read(root, mc.level.registryAccess().lookupOrThrow(Registries.BLOCK));
            if (blocks.isEmpty()) {
                ChatUtils.warning("(highlight)%s(default) is empty.", build.name());
                return;
            }
            String f = root.getCompoundOrEmpty("Metadata").getStringOr("BitClientFacing", "south");
            Direction facing = Direction.byName(f.toLowerCase(Locale.ROOT));
            if (facing == null || facing.getAxis().isVertical()) facing = Direction.SOUTH;
            active = new Loaded(build.name(), facing, blocks);
            nudge = BlockPos.ZERO;
            turn = 0;
            anchor = null;
            ChatUtils.info("(highlight)%s(default) -- right click places it, the wheel pushes it the way you look, shift + the wheel turns it, Esc puts it away.", build.name());
        } catch (Exception e) {
            ChatUtils.error("Could not read (highlight)%s(default): %s", build.name(), e.getMessage());
        }
    }

    /**
     * The wheel pushes it a block a notch (ten with Ctrl) along the axis the crosshair points nearest -- away from you
     * for wheel up: look ahead and it slides forward / back, look down and it sinks / rises (user 2026-12-03: "have the
     * scroll wheel adjust the schematic the direction the cursor is facing"; it was up / down only). Shift + the wheel
     * turns it a quarter a notch, clockwise for wheel up ("let me do shift + scroll to rotate the schematic").
     */
    public static void scroll(double value) {
        int notch = value > 0 ? 1 : value < 0 ? -1 : 0;
        boolean shift = InputConstants.isKeyDown(InputConstants.KEY_LSHIFT) || InputConstants.isKeyDown(InputConstants.KEY_RSHIFT);
        if (shift) {
            turn = (turn + notch) & 3;
            return;
        }
        boolean ctrl = InputConstants.isKeyDown(InputConstants.KEY_LCONTROL) || InputConstants.isKeyDown(InputConstants.KEY_RCONTROL);
        if (mc.player == null) return;
        Direction look = Direction.getApproximateNearest(mc.player.getLookAngle());
        nudge = nudge().relative(look, notch * (ctrl ? 10 : 1));
    }

    /** Where the active build goes right now: world positions + turned states. */
    private static List<Placed> layout() {
        if (active == null || mc.player == null) return List.of();
        if (anchor == null || anchorFacing == null) {
            anchorFacing = mc.player.getDirection();
            anchor = target(anchorFacing);
        }
        Direction facing = anchorFacing;
        Rotation rotation = rotationFor(active.builtFacing(), facing);
        for (int t = 0; t < turn; t++) rotation = rotation.getRotated(Rotation.CLOCKWISE_90);

        int minX = Integer.MAX_VALUE, minY = Integer.MAX_VALUE, minZ = Integer.MAX_VALUE;
        int maxX = Integer.MIN_VALUE, maxZ = Integer.MIN_VALUE;
        List<Placed> turned = new ArrayList<>(active.blocks().size());
        for (Placed p : active.blocks()) {
            BlockPos o = rotate(p.offset(), rotation);
            turned.add(new Placed(o, p.state().rotate(rotation)));
            minX = Math.min(minX, o.getX()); maxX = Math.max(maxX, o.getX());
            minY = Math.min(minY, o.getY());
            minZ = Math.min(minZ, o.getZ()); maxZ = Math.max(maxZ, o.getZ());
        }
        BlockPos base = anchor.offset(-(minX + maxX) / 2, -minY, -(minZ + maxZ) / 2).offset(nudge());
        List<Placed> out = new ArrayList<>(turned.size());
        for (Placed p : turned) out.add(new Placed(base.offset(p.offset()), p.state()));
        return out;
    }

    private static MeshBuilder holoMesh;
    /** The block atlas, as the quads' own sprites name it (TextureAtlas.LOCATION_BLOCKS is deprecated in 26.3). */
    private static Identifier atlasId;
    private static final List<BlockStateModelPart> PARTS = new ArrayList<>();
    private static final RandomSource RANDOM = RandomSource.create();

    /**
     * The hologram: every block's REAL model -- its baked quads with their block-atlas textures, Minecraft's face shade
     * and grass / leaf tint -- at HOLO_ALPHA, depth-tested against the world (user 2026-12-03, on the first, coloured-box
     * hologram: "the hologram looks nothing like there blocks ... where are the textures?"). Faces against a solid block
     * of the same build are left out. Blocks with no baked model (chests and other block-entity blocks) fall back to a
     * box in their map colour.
     */
    public static void render(Render3DEvent event) {
        if (active == null || mc.level == null || mc.gui.screen() != null) return;
        List<Placed> blocks = layout();
        Map<BlockPos, BlockState> at = new HashMap<>(blocks.size() * 2);
        for (Placed p : blocks) at.put(p.offset(), p.state());

        if (holoMesh == null) holoMesh = new MeshBuilder(MeteorRenderPipelines.WORLD_TEXTURED_DEPTH);
        holoMesh.begin();
        atlasId = null;
        Color c = new Color(), line = new Color();
        for (Placed p : blocks) {
            BlockPos pos = p.offset();
            BlockState state = p.state();
            if (state.getRenderShape() == RenderShape.MODEL) {
                modelQuads(state, pos, at, c);
                continue;
            }
            int rgb = state.getMapColor(mc.level, pos).col;
            if (rgb == 0) rgb = 0xBFEFFF;
            int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
            c.set(r, g, b, HOLO_ALPHA);
            line.set(Math.min(255, r + 40), Math.min(255, g + 40), Math.min(255, b + 40), 255);
            VoxelShape shape = state.getShape(mc.level, pos);
            AABB box = shape.isEmpty() ? new AABB(0, 0, 0, 1, 1, 1) : shape.bounds();
            event.depthRenderer.box(pos.getX() + box.minX, pos.getY() + box.minY, pos.getZ() + box.minZ,
                pos.getX() + box.maxX, pos.getY() + box.maxY, pos.getZ() + box.maxZ, c, line, ShapeMode.Both, 0);
        }

        if (atlasId == null) return;   // nothing textured this frame
        AbstractTexture atlas = mc.getTextureManager().getTexture(atlasId);
        MeshRenderer.begin()
            .attachments(mc.gameRenderer.mainRenderTarget())
            .pipeline(MeteorRenderPipelines.WORLD_TEXTURED_DEPTH)
            .mesh(holoMesh, event.matrices)
            .sampler("u_Texture", atlas.getTextureView(), atlas.getSampler())
            .end();
    }

    private static void modelQuads(BlockState state, BlockPos pos, Map<BlockPos, BlockState> at, Color c) {
        BlockStateModel model = mc.getModelManager().getBlockStateModelSet().get(state);
        RANDOM.setSeed(state.getSeed(pos));
        PARTS.clear();
        model.collectParts(RANDOM, PARTS);
        Vec3 off = state.getOffset(pos);
        double ox = pos.getX() + off.x, oy = pos.getY() + off.y, oz = pos.getZ() + off.z;
        for (BlockStateModelPart part : PARTS) {
            for (Direction d : Direction.values()) {
                BlockState next = at.get(pos.relative(d));
                if (next != null && next.isSolidRender()) continue;   // hidden behind the build's own block
                for (BakedQuad q : part.getQuads(d)) quad(q, state, pos, ox, oy, oz, c);
            }
            for (BakedQuad q : part.getQuads(null)) quad(q, state, pos, ox, oy, oz, c);
        }
        PARTS.clear();
    }

    private static void quad(BakedQuad q, BlockState state, BlockPos pos, double ox, double oy, double oz, Color c) {
        BakedQuad.MaterialInfo m = q.materialInfo();
        if (atlasId == null) atlasId = m.sprite().atlasLocation();
        int rgb = 0xFFFFFF;
        if (m.isTinted()) {
            BlockTintSource tint = mc.getBlockColors().getTintSource(state, m.tintIndex());
            if (tint != null) rgb = tint.colorInWorld(state, mc.level, pos) & 0xFFFFFF;
        }
        Direction shadeDir = m.shadeDirectionOverride() != null ? m.shadeDirectionOverride() : q.direction();
        float shade = switch (shadeDir) {   // Minecraft's own face shade (ClientLevel.getShade, overworld)
            case DOWN -> 0.5f;
            case UP -> 1.0f;
            case NORTH, SOUTH -> 0.8f;
            case WEST, EAST -> 0.6f;
        };
        c.set((int) (((rgb >> 16) & 255) * shade), (int) (((rgb >> 8) & 255) * shade), (int) ((rgb & 255) * shade), HOLO_ALPHA);

        holoMesh.ensureQuadCapacity();
        int[] i = new int[4];
        for (int v = 0; v < 4; v++) {
            Vector3fc p = q.position(v);
            long uv = q.packedUV(v);
            i[v] = holoMesh.vec3(ox + p.x(), oy + p.y(), oz + p.z()).vec2(UVPair.unpackU(uv), UVPair.unpackV(uv)).color(c).next();
        }
        holoMesh.quad(i[0], i[1], i[2], i[3]);
    }

    /** Right click: put the hologram down for real. */
    public static void place() {
        if (active == null || mc.player == null || mc.level == null) return;
        List<Placed> blocks = layout();
        String name = active.name();

        if (mc.hasSingleplayerServer() && mc.getSingleplayerServer() != null) {
            var server = mc.getSingleplayerServer();
            var dimension = mc.level.dimension();
            server.execute(() -> {
                ServerLevel level = server.getLevel(dimension);
                if (level == null) return;
                // What was there, block entity data included (a chest's items), for Ctrl+Z.
                List<Placed> before = new ArrayList<>(blocks.size());
                Map<BlockPos, CompoundTag> data = new HashMap<>();
                for (Placed p : blocks) {
                    BlockPos pos = p.offset();
                    before.add(new Placed(pos, level.getBlockState(pos)));
                    BlockEntity be = level.getBlockEntity(pos);
                    if (be != null) data.put(pos, be.saveWithFullMetadata(level.registryAccess()));
                }
                for (Placed p : blocks) level.setBlock(p.offset(), p.state(), SET_FLAGS);
                pushUndo(name, () -> server.execute(() -> {
                    ServerLevel l = server.getLevel(dimension);
                    if (l == null) return;
                    for (Placed p : before) l.setBlock(p.offset(), p.state(), SET_FLAGS);
                    for (Map.Entry<BlockPos, CompoundTag> e : data.entrySet()) {
                        BlockEntity be = l.getBlockEntity(e.getKey());
                        if (be == null) continue;
                        be.loadWithComponents(TagValueInput.create(ProblemReporter.DISCARDING, l.registryAccess(), e.getValue()));
                        be.setChanged();
                        BlockState st = l.getBlockState(e.getKey());
                        l.sendBlockUpdated(e.getKey(), st, st, Block.UPDATE_ALL);
                    }
                }));
            });
        } else {
            if (mc.getConnection() == null) return;
            if (blocks.size() > MAX_COMMANDS) {
                ChatUtils.warning("(highlight)%s(default) has %d blocks -- too many to send as /setblock (max %d).", name, blocks.size(), MAX_COMMANDS);
                return;
            }
            // On a server only the blocks we can see come back (no chest contents).
            List<Placed> before = new ArrayList<>(blocks.size());
            for (Placed p : blocks) before.add(new Placed(p.offset(), mc.level.getBlockState(p.offset())));
            for (Placed p : blocks) setblock(p);
            pushUndo(name, () -> before.forEach(BuildPlacer::setblock));
        }
        BlockPos at = blocks.getFirst().offset();
        ChatUtils.info("Placed (highlight)%s(default) -- %d blocks near %d, %d, %d.", name, blocks.size(), at.getX(), at.getY(), at.getZ());
    }

    /**
     * Ctrl+Z (user 2026-12-03: "create me a ctrl+z function to go back a step"): takes the last placement back -- the
     * blocks that were there return (in singleplayer with their block entity data, so a chest built over gets its
     * items back). Steps back through up to MAX_UNDO placements, newest first. Kept for this session only.
     */
    public static void undo() {
        Map.Entry<String, Runnable> step;
        synchronized (BuildPlacer.class) {
            step = undoStack().pollFirst();
        }
        if (step == null) {
            ChatUtils.info("Nothing to undo.");
            return;
        }
        step.getValue().run();
        int left;
        synchronized (BuildPlacer.class) {
            left = undoStack().size();
        }
        ChatUtils.info("Undid (highlight)%s(default)%s.", step.getKey(), left > 0 ? " -- " + left + " more to go back" : "");
    }

    private static void pushUndo(String name, Runnable restore) {
        synchronized (BuildPlacer.class) {
            java.util.Deque<Map.Entry<String, Runnable>> stack = undoStack();
            stack.addFirst(Map.entry(name, restore));
            while (stack.size() > MAX_UNDO) stack.removeLast();
        }
    }

    /** Undo steps, newest first: a JDK deque of (name, restore) so it needs no new class (goes in live). */
    private static java.util.Deque<Map.Entry<String, Runnable>> undoStack() {
        if (undo == null) undo = new java.util.ArrayDeque<>();
        return undo;
    }

    private static void setblock(Placed p) {
        if (mc.getConnection() == null) return;
        BlockPos pos = p.offset();
        mc.getConnection().sendCommand("setblock " + pos.getX() + " " + pos.getY() + " " + pos.getZ() + " " + BlockStateParser.serialize(p.state()));
    }

    /** Next stick right click sets Litematica's corner 2 (else corner 1). */
    private static boolean stickCorner2;

    /**
     * STICK SELECTION (user 2026-12-03: "when right clicking while holding a stick, let me right click to select the
     * first block then right click again on the opposite corner to make a box. this is what litematica already does so
     * use its implementations"): each right click with a stick sets Litematica's area-selection corner 1, then 2, then 1
     * again... through Litematica's own SelectionManager.setPositionOfCurrentSelectionToRayTrace (the call its tool
     * makes), so the box is Litematica's selection -- its render, its Save Schematic (which lands in schematics/ and so
     * in the B menu). Puts Litematica's tool mode on Area Selection; makes a selection if there is none. By reflection
     * (no build dependency). False = Litematica missing / failed: leave the click alone.
     */
    public static boolean stickCorner() {
        try {
            Class<?> dm = Class.forName("fi.dy.masa.litematica.data.DataManager");
            Object sm = dm.getMethod("getSelectionManager").invoke(null);
            Class<?> smc = sm.getClass();
            Class<?> toolMode = Class.forName("fi.dy.masa.litematica.tool.ToolMode");
            dm.getMethod("setToolMode", toolMode).invoke(null, enumValue(toolMode, "AREA_SELECTION"));

            Object sel = smc.getMethod("getCurrentSelection").invoke(sm);
            if (sel == null) {
                Path dir = (Path) dm.getMethod("getAreaSelectionsBaseDirectory").invoke(null);
                String id = (String) smc.getMethod("createNewSelection", Path.class, String.class).invoke(sm, dir, "bitclient");
                smc.getMethod("setCurrentSelection", String.class).invoke(sm, id);
                sel = smc.getMethod("getCurrentSelection").invoke(sm);
                if (sel == null) {
                    ChatUtils.warning("Litematica has no area selection to put corners in.");
                    return true;
                }
                stickCorner2 = false;
            }

            // No box (cleared when the stick was put away): start a new one where you look, at corner 1.
            if (sel.getClass().getMethod("getSelectedSubRegionBox").invoke(sel) == null) {
                BlockPos start = mc.hitResult instanceof BlockHitResult bhr && mc.hitResult.getType() == HitResult.Type.BLOCK
                    ? bhr.getBlockPos() : mc.player.blockPosition();
                sel.getClass().getMethod("createNewSubRegionBox", BlockPos.class, String.class).invoke(sel, start, "Unnamed");
                stickCorner2 = false;
            }

            Class<?> corner = Class.forName("fi.dy.masa.litematica.util.PositionUtils$Corner");
            boolean second = stickCorner2;
            smc.getMethod("setPositionOfCurrentSelectionToRayTrace", net.minecraft.client.Minecraft.class, corner, boolean.class, double.class)
                .invoke(sm, mc, enumValue(corner, second ? "CORNER_2" : "CORNER_1"), false, 200.0);
            stickCorner2 = !second;

            Object box = sel.getClass().getMethod("getSelectedSubRegionBox").invoke(sel);
            if (box != null) {
                BlockPos a = (BlockPos) box.getClass().getMethod("getPos1").invoke(box);
                BlockPos b = (BlockPos) box.getClass().getMethod("getPos2").invoke(box);
                if (!second && a != null) {
                    ChatUtils.info("Corner 1 at %d, %d, %d -- right click the opposite corner.", a.getX(), a.getY(), a.getZ());
                } else if (a != null && b != null) {
                    int sx = Math.abs(a.getX() - b.getX()) + 1, sy = Math.abs(a.getY() - b.getY()) + 1, sz = Math.abs(a.getZ() - b.getZ()) + 1;
                    ChatUtils.info("Corner 2 at %d, %d, %d -- box %d x %d x %d.", b.getX(), b.getY(), b.getZ(), sx, sy, sz);
                }
            }
            return true;
        } catch (ClassNotFoundException e) {
            return false;
        } catch (Throwable t) {
            meteordevelopment.meteorclient.MeteorClient.LOG.warn("BitClient stick selection failed", t);
            return false;
        }
    }

    private static boolean litematicaToolOff;
    private static boolean heldStick;

    /**
     * Every tick: putting the stick away clears the selected area (user 2026-12-03: "when I select off the stick,
     * remove the selected area") -- Litematica's current selection loses its boxes, and the next stick right click
     * starts a new box at corner 1. Only the selection goes; no blocks are touched (Delete does that).
     */
    /**
     * #thisway (= #forward) <distance> WALKS (user 2026-12-03: "remove the path function and just have it do #thisway
     * (distance)"): Baritone's own command only sets the goal and waits for #path. Its registry entry is swapped, once,
     * for a stand-in (a java.lang.reflect.Proxy -- no new class, so it goes into a running game) that runs the original
     * -- same goal, same "Goal: ..." line, same errors -- and then starts the path. #stop still cancels.
     */
    private static boolean thisWayHooked;

    private static void thisWayWalks() {
        if (thisWayHooked || mc.player == null) return;
        thisWayHooked = true; // (once a session, success or not)
        try {
            baritone.api.IBaritone b = baritone.api.BaritoneAPI.getProvider().getPrimaryBaritone();
            var reg = b.getCommandManager().getRegistry();
            baritone.api.command.ICommand orig = b.getCommandManager().getCommand("thisway");
            if (orig == null || java.lang.reflect.Proxy.isProxyClass(orig.getClass())) return;
            baritone.api.command.ICommand walks = (baritone.api.command.ICommand) java.lang.reflect.Proxy.newProxyInstance(
                baritone.api.command.ICommand.class.getClassLoader(), new Class<?>[] {baritone.api.command.ICommand.class},
                (proxy, m, a) -> {
                    if (m.getDeclaringClass() == Object.class) {
                        return switch (m.getName()) {
                            case "equals" -> proxy == a[0];
                            case "hashCode" -> System.identityHashCode(proxy);
                            default -> "BitClient thisway (walks)";
                        };
                    }
                    Object r;
                    try {
                        r = m.invoke(orig, a);
                    } catch (java.lang.reflect.InvocationTargetException e) {
                        throw e.getCause();
                    }
                    if (m.getName().equals("execute")) b.getCustomGoalProcess().path();
                    return r;
                });
            reg.unregister(orig);
            reg.register(walks);
            meteordevelopment.meteorclient.MeteorClient.LOG.info("BitClient: #thisway / #forward now walk (path started with the goal)");
        } catch (Throwable t) {
            meteordevelopment.meteorclient.MeteorClient.LOG.warn("BitClient: #thisway hook failed", t);
        }
    }

    public static void stickTick() {
        hideLitematicaToolHud();
        liveCommands();
        thisWayWalks();
        baritoneSlashLive();
        boolean holding = mc.player != null && mc.player.getMainHandItem().is(net.minecraft.world.item.Items.STICK);
        if (heldStick && !holding) {
            stickCorner2 = false;
            try {
                Class<?> dm = Class.forName("fi.dy.masa.litematica.data.DataManager");
                Object sm = dm.getMethod("getSelectionManager").invoke(null);
                Object sel = sm.getClass().getMethod("getCurrentSelection").invoke(sm);
                if (sel != null) {
                    // Simple mode (this instance's) can't drop its one box -- removeAllSubRegionBoxes is a no-op there
                    // (user 2026-12-03: "its still not working ... the selected area should be removed") -- so empty
                    // its corners: Litematica draws nothing for a box with no corners, and Delete / set see no box.
                    sel.getClass().getMethod("removeAllSubRegionBoxes").invoke(sel);
                    Object box = sel.getClass().getMethod("getSelectedSubRegionBox").invoke(sel);
                    if (box != null) {
                        box.getClass().getMethod("setPos1", BlockPos.class).invoke(box, (Object) null);
                        box.getClass().getMethod("setPos2", BlockPos.class).invoke(box, (Object) null);
                    }
                }
            } catch (Throwable t) {
                // no Litematica
            }
        }
        heldStick = holding;
    }

    /**
     * Litematica's TOOL HUD (Area [Simple mode] / Origin / Sub-region / Dim / Corners Mode / Mode [1/9], bottom left
     * while the stick is held) off (user 2026-12-03: "remove this text associated with litematica when the stick is
     * selected"). It has no switch of its own -- it draws whenever Generic.toolItemEnabled is on and the tool item is
     * held -- so that goes off: Litematica's own stick clicks stop too (stickCorner() owns the stick, calling the
     * selection manager directly), while the selection box still draws (OverlayRenderer does not read it). Once a
     * session, from the tick; Litematica writes it to config/litematica.json itself.
     */
    public static void hideLitematicaToolHud() {
        if (litematicaToolOff) return;
        litematicaToolOff = true;
        try {
            Class<?> generic = Class.forName("fi.dy.masa.litematica.config.Configs$Generic");
            Object opt = generic.getField("TOOL_ITEM_ENABLED").get(null);
            opt.getClass().getMethod("setBooleanValue", boolean.class).invoke(opt, false);
        } catch (Throwable t) {
            // no Litematica: nothing to hide
        }
    }

    /** The corners of Litematica's selected box (corner 1, corner 2), or null if there is none / no Litematica. */
    private static BlockPos[] litematicaBox() {
        try {
            Class<?> dm = Class.forName("fi.dy.masa.litematica.data.DataManager");
            Object sm = dm.getMethod("getSelectionManager").invoke(null);
            Object sel = sm.getClass().getMethod("getCurrentSelection").invoke(sm);
            if (sel == null) return null;
            Object box = sel.getClass().getMethod("getSelectedSubRegionBox").invoke(sel);
            if (box == null) return null;
            BlockPos a = (BlockPos) box.getClass().getMethod("getPos1").invoke(box);
            BlockPos b = (BlockPos) box.getClass().getMethod("getPos2").invoke(box);
            return a == null || b == null ? null : new BlockPos[]{a, b};
        } catch (Throwable t) {
            return null;
        }
    }

    private static final int MAX_DELETE = 262_144;   // 64 x 64 x 64

    /**
     * DELETE (user 2026-12-03: "let me select 2 corners, then let me push the delete key to remove the selected
     * blocks"): every block in Litematica's selected box (the stick's two corners) becomes air -- water and lava too.
     * Ctrl+Z puts them all back (singleplayer: with chest contents etc.; containers do not spill). Capped at MAX_DELETE
     * blocks. Singleplayer straight into the world; on a server one /fill (no undo of block entity data there).
     * False = no selection: the key is left alone.
     */
    public static boolean deleteSelection() {
        return fillSelection(Blocks.AIR.defaultBlockState(), "delete");
    }

    /**
     * Every block of Litematica's selected box becomes {@code fill} -- Delete (air) and /set. Blocks already that state
     * are left alone. Ctrl+Z undoes it. False = no selection.
     */
    public static boolean fillSelection(BlockState fill, String verb) {
        if (mc.player == null || mc.level == null) return false;
        BlockPos[] c = litematicaBox();
        if (c == null) return false;
        BlockPos lo = BlockPos.min(c[0], c[1]), hi = BlockPos.max(c[0], c[1]);
        long volume = (long) (hi.getX() - lo.getX() + 1) * (hi.getY() - lo.getY() + 1) * (hi.getZ() - lo.getZ() + 1);
        if (volume > MAX_DELETE) {
            ChatUtils.warning("Selection is %d blocks -- too big (max %d).", volume, MAX_DELETE);
            return true;
        }
        String size = (hi.getX() - lo.getX() + 1) + " x " + (hi.getY() - lo.getY() + 1) + " x " + (hi.getZ() - lo.getZ() + 1);
        String what = verb + " " + size;
        String done = fill.isAir() ? "Deleted" : "Set";
        String to = fill.isAir() ? "" : " to " + BlockStateParser.serialize(fill);

        if (mc.hasSingleplayerServer() && mc.getSingleplayerServer() != null) {
            var server = mc.getSingleplayerServer();
            var dimension = mc.level.dimension();
            server.execute(() -> {
                ServerLevel level = server.getLevel(dimension);
                if (level == null) return;
                List<Placed> before = new ArrayList<>();
                Map<BlockPos, CompoundTag> data = new HashMap<>();
                for (BlockPos pos : BlockPos.betweenClosed(lo, hi)) {
                    BlockState st = level.getBlockState(pos);
                    if (st == fill) continue;
                    BlockPos at = pos.immutable();
                    before.add(new Placed(at, st));
                    BlockEntity be = level.getBlockEntity(at);
                    if (be != null) data.put(at, be.saveWithFullMetadata(level.registryAccess()));
                }
                for (Placed p : before) level.setBlock(p.offset(), fill, SET_FLAGS);
                int n = before.size();
                pushUndo(what, () -> server.execute(() -> {
                    ServerLevel l = server.getLevel(dimension);
                    if (l == null) return;
                    for (Placed p : before) l.setBlock(p.offset(), p.state(), SET_FLAGS);
                    for (Map.Entry<BlockPos, CompoundTag> e : data.entrySet()) {
                        BlockEntity be = l.getBlockEntity(e.getKey());
                        if (be == null) continue;
                        be.loadWithComponents(TagValueInput.create(ProblemReporter.DISCARDING, l.registryAccess(), e.getValue()));
                        be.setChanged();
                        BlockState st = l.getBlockState(e.getKey());
                        l.sendBlockUpdated(e.getKey(), st, st, Block.UPDATE_ALL);
                    }
                }));
                mc.execute(() -> ChatUtils.info("%s %d blocks (%s)%s -- Ctrl+Z brings them back.", done, n, size, to));
            });
        } else {
            if (mc.getConnection() == null) return true;
            List<Placed> before = new ArrayList<>();
            for (BlockPos pos : BlockPos.betweenClosed(lo, hi)) {
                BlockState st = mc.level.getBlockState(pos);
                if (st != fill) before.add(new Placed(pos.immutable(), st));
            }
            mc.getConnection().sendCommand("fill " + lo.getX() + " " + lo.getY() + " " + lo.getZ() + " " + hi.getX() + " " + hi.getY() + " " + hi.getZ() + " " + BlockStateParser.serialize(fill));
            if (before.size() <= MAX_COMMANDS) pushUndo(what, () -> before.forEach(BuildPlacer::setblock));
            ChatUtils.info("%s %d blocks (%s)%s%s.", done, before.size(), size, to, before.size() <= MAX_COMMANDS ? " -- Ctrl+Z brings them back" : "");
        }
        return true;
    }

    /**
     * /set <block> (user 2026-12-03: "give me a command thats /set (block). when 2 corners are selected ... it will fill
     * the selected area with the block typed in. so example /set grass"): a Fabric client command (registered from
     * GamemodeShortcuts' callback), so it tab-completes block names and never reaches the server as "/set". The block
     * is read like /setblock's (states allowed: oak_stairs[facing=east]); a name that is only a block with "_block"
     * on the end is taken that way -- grass -> grass_block, slime -> slime_block. Fills via fillSelection (Ctrl+Z).
     */
    public static void registerSetCommand(com.mojang.brigadier.CommandDispatcher<net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource> dispatcher) {
        // /craft pickaxe -- see CraftBot (before Baritone's, so the name is ours)
        dispatcher.register(net.fabricmc.fabric.api.client.command.v2.ClientCommands.literal("craft")
            .executes(ctx -> {
                CraftBot.command("");
                return 1;
            })
            .then(net.fabricmc.fabric.api.client.command.v2.ClientCommands.argument("what", com.mojang.brigadier.arguments.StringArgumentType.greedyString())
                .suggests((ctx, builder) -> net.minecraft.commands.SharedSuggestionProvider.suggest(CraftBot.what(), builder))
                .executes(ctx -> {
                    CraftBot.command(com.mojang.brigadier.arguments.StringArgumentType.getString(ctx, "what"));
                    return 1;
                })));
        registerBaritoneSlash(dispatcher);
        // /ground clear -- see groundClear()
        dispatcher.register(net.fabricmc.fabric.api.client.command.v2.ClientCommands.literal("ground")
            .then(net.fabricmc.fabric.api.client.command.v2.ClientCommands.literal("clear").executes(ctx -> {
                groundClear();
                return 1;
            })));
        dispatcher.register(net.fabricmc.fabric.api.client.command.v2.ClientCommands.literal("set")
            .then(net.fabricmc.fabric.api.client.command.v2.ClientCommands.argument("block", com.mojang.brigadier.arguments.StringArgumentType.greedyString())
                .suggests((ctx, builder) -> net.minecraft.commands.SharedSuggestionProvider.suggestResource(
                    net.minecraft.core.registries.BuiltInRegistries.BLOCK.keySet(), builder))
                .executes(ctx -> {
                    setCommand(com.mojang.brigadier.arguments.StringArgumentType.getString(ctx, "block"));
                    return 1;
                })));
    }

    /**
     * BARITONE ON "/" (user 2026-12-03: "instead of using # can you use /"): every Baritone command -- /thisway 100,
     * /goto, /mine, /stop, /follow ... -- registered as a client command that hands the line to Baritone (its command
     * manager, not the chat, so nothing reaches the server). "#" still works. Left to the game / the server where a name
     * is already taken: our /set and /ground, the vanilla /help, and /home (servers' own). Arguments tab-complete from
     * Baritone.
     */
    private static final java.util.Set<String> BARITONE_SLASH_SKIP = java.util.Set.of("set", "ground", "help", "home");

    private static void registerBaritoneSlash(com.mojang.brigadier.CommandDispatcher<net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource> dispatcher) {
        try {
            var mgr = baritone.api.BaritoneAPI.getProvider().getPrimaryBaritone().getCommandManager();
            java.lang.reflect.Method exec = baritone.api.command.manager.ICommandManager.class.getMethod("execute", String.class);
            java.lang.reflect.Method tab = baritone.api.command.manager.ICommandManager.class.getMethod("tabComplete", String.class);
            java.util.Set<String> skip = BARITONE_SLASH_SKIP != null ? BARITONE_SLASH_SKIP : java.util.Set.of("set", "ground", "help", "home"); // (a live swap leaves a new static null)
            int n = 0;
            for (baritone.api.command.ICommand c : mgr.getRegistry().entries) {
                for (String name : c.getNames()) {
                    String nm = name.toLowerCase(java.util.Locale.ROOT);
                    if (skip.contains(nm) || dispatcher.getRoot().getChild(nm) != null) continue;
                    dispatcher.register(net.fabricmc.fabric.api.client.command.v2.ClientCommands.literal(nm)
                        .executes(ctx -> {
                            if (nm.equals("stop") || nm.equals("cancel") || nm.equals("forcecancel")) CraftBot.stop("Stopped.");
                            baritoneRun(exec, mgr, nm);
                            return 1;
                        })
                        .then(net.fabricmc.fabric.api.client.command.v2.ClientCommands.argument("args", com.mojang.brigadier.arguments.StringArgumentType.greedyString())
                            .suggests((ctx, b) -> {
                                String rem = b.getRemaining();
                                var off = b.createOffset(b.getStart() + rem.lastIndexOf(' ') + 1);
                                try {
                                    @SuppressWarnings("unchecked")
                                    java.util.stream.Stream<String> st = (java.util.stream.Stream<String>) tab.invoke(mgr, nm + " " + rem);
                                    st.forEach(off::suggest);
                                } catch (Throwable ignored) {
                                }
                                return off.buildFuture();
                            })
                            .executes(ctx -> {
                                String rest = com.mojang.brigadier.arguments.StringArgumentType.getString(ctx, "args");
                                if (nm.equals("find") && !rest.isBlank()) findGrouped(rest.trim()); // (grouped -- see findGrouped)
                                else if (nm.equals("mine")) baritoneRun(exec, mgr, "mine " + mineArgs(rest)); // (count anywhere -- see mineArgs)
                                else baritoneRun(exec, mgr, nm + " " + rest);
                                return 1;
                            })));
                    n++;
                }
            }
            meteordevelopment.meteorclient.MeteorClient.LOG.info("BitClient: {} Baritone commands on /", n);
        } catch (Throwable t) {
            meteordevelopment.meteorclient.MeteorClient.LOG.warn("BitClient: Baritone on / failed", t);
        }
    }

    /**
     * /mine cobblestone 10 (user 2026-12-03: "is there a way to mine a specific amount of something? like /mine
     * cobblestone 10"): Baritone takes the count FIRST (mine 10 cobblestone) and stops once that many are in the bag;
     * here it may come anywhere -- moved to the front. Cobblestone is mostly got by mining STONE (which drops it), so
     * asking for cobblestone mines stone too (Baritone counts the cobblestone either way).
     */
    private static String mineArgs(String rest) {
        List<String> words = new ArrayList<>(java.util.Arrays.asList(rest.trim().split("\\s+")));
        words.removeIf(String::isEmpty);
        String count = null;
        for (int i = 0; i < words.size(); i++) {
            if (words.get(i).matches("\\d+")) {
                count = words.remove(i);
                break;
            }
        }
        boolean cobble = words.stream().anyMatch(w -> w.replace("minecraft:", "").equals("cobblestone"));
        boolean stone = words.stream().anyMatch(w -> w.replace("minecraft:", "").equals("stone"));
        if (cobble && !stone) words.add("stone");
        if (count != null) words.add(0, count);
        return String.join(" ", words);
    }

    private static void baritoneRun(java.lang.reflect.Method exec, Object mgr, String line) {
        try {
            exec.invoke(mgr, line);
        } catch (Throwable t) {
            meteordevelopment.meteorclient.MeteorClient.LOG.warn("BitClient: Baritone /{} failed", line, t);
        }
    }

    /**
     * /find <block> GOES TO THE NEAREST (user 2026-12-03: "why is /find nether_portal not working" -- Baritone's own find
     * printed every block it knows, 1,401 lines of portal blocks at once -- then "you shouldnt have to list them out, just
     * go to the nearest one"): the blocks Baritone has cached in this dimension (as its find), touching blocks joined into
     * one thing (a portal, a double chest), and Baritone sent to the nearest -- one line in chat says where. "#find" is
     * still Baritone's own list.
     */
    private static void findGrouped(String arg) {
        try {
            baritone.api.IBaritone b = baritone.api.BaritoneAPI.getProvider().getPrimaryBaritone();
            String name = arg.split("\\s+")[0];
            net.minecraft.world.level.block.Block block = baritone.api.utils.BlockUtils.stringToBlockNullable(name);
            if (block == null) {
                baritone.api.utils.Helper.HELPER.logDirect("No block called \"" + name + "\"");
                return;
            }
            String id = baritone.api.utils.BlockUtils.blockToString(block);
            var feet = b.getPlayerContext().playerFeet();
            var world = b.getWorldProvider().getCurrentWorld();
            java.util.List<BlockPos> found = world == null ? java.util.List.of()
                : world.getCachedWorld().getLocationsOf(id, Integer.MAX_VALUE, feet.x, feet.z, 4);
            if (found.isEmpty()) {
                baritone.api.utils.Helper.HELPER.logDirect("No " + id + " known yet -- only blocks in chunks you have loaded are cached");
                return;
            }
            // join touching blocks into groups
            java.util.Set<Long> left = new java.util.HashSet<>();
            for (BlockPos p : found) left.add(p.asLong());
            record Group(BlockPos near, double dist, int count) {}
            java.util.List<Group> groups = new ArrayList<>();
            java.util.ArrayDeque<Long> queue = new java.util.ArrayDeque<>();
            for (BlockPos start : found) {
                if (!left.remove(start.asLong())) continue;
                queue.add(start.asLong());
                BlockPos best = start;
                double bd = Double.MAX_VALUE;
                int count = 0;
                while (!queue.isEmpty()) {
                    BlockPos p = BlockPos.of(queue.poll());
                    count++;
                    double d = p.distSqr(new BlockPos(feet.x, feet.y, feet.z));
                    if (d < bd) {
                        bd = d;
                        best = p;
                    }
                    for (int dx = -1; dx <= 1; dx++)
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dz = -1; dz <= 1; dz++) {
                                long q = p.offset(dx, dy, dz).asLong();
                                if (left.remove(q)) queue.add(q);
                            }
                }
                groups.add(new Group(best, Math.sqrt(bd), count));
            }
            groups.sort(java.util.Comparator.comparingDouble(Group::dist));
            // GO TO THE NEAREST (user 2026-12-03: "you shouldnt have to list them out, just go to the nearest one"): a
            // portal is walked INTO (its bottom block, feet in it -- through it you go); anything else, to stand beside
            Group g = groups.get(0);
            BlockPos p = g.near();
            boolean walkIn = block == net.minecraft.world.level.block.Blocks.NETHER_PORTAL;
            if (walkIn) {
                java.util.Set<Long> all = new java.util.HashSet<>();
                for (BlockPos q : found) all.add(q.asLong());
                while (all.contains(p.below().asLong())) p = p.below();
            }
            b.getCustomGoalProcess().setGoalAndPath(walkIn ? new baritone.api.pathing.goals.GoalBlock(p)
                : new baritone.api.pathing.goals.GoalGetToBlock(p));
            double ang = Math.toDegrees(Math.atan2(p.getX() - feet.x, -(p.getZ() - feet.z))); // 0 = north (-Z), 90 = east
            String[] dirs = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            String dir = dirs[(int) Math.round(((ang % 360) + 360) % 360 / 45.0) % 8];
            String what = id.replace("minecraft:", "").replace('_', ' ');
            baritone.api.utils.Helper.HELPER.logDirect(String.format("Going to the nearest %s: %d %d %d, %,d blocks %s (/stop to cancel)",
                what, p.getX(), p.getY(), p.getZ(), Math.round(g.dist()), dir));
        } catch (Throwable t) {
            meteordevelopment.meteorclient.MeteorClient.LOG.warn("BitClient: /find failed", t);
        }
    }

    private static boolean baritoneSlashDone;

    private static void baritoneSlashLive() {
        if (baritoneSlashDone || mc.player == null) return;
        baritoneSlashDone = true;
        try {
            Class<?> internals = Class.forName("net.fabricmc.fabric.impl.command.client.ClientCommandInternals");
            @SuppressWarnings("unchecked")
            var dispatcher = (com.mojang.brigadier.CommandDispatcher<net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource>)
                internals.getMethod("getActiveDispatcher").invoke(null);
            if (dispatcher != null && dispatcher.getRoot().getChild("thisway") == null) registerBaritoneSlash(dispatcher);
        } catch (Throwable t) {
            // the next join registers them anyway
        }
    }

    /**
     * A game that was already running when a command was added has it in Fabric's ACTIVE dispatcher too (it is only
     * rebuilt on joining a world), so it runs at once -- tab completion follows on the next join. Once per session.
     */
    private static boolean liveCommandsDone;

    private static void liveCommands() {
        if (liveCommandsDone) return;
        liveCommandsDone = true;
        try {
            Class<?> internals = Class.forName("net.fabricmc.fabric.impl.command.client.ClientCommandInternals");
            @SuppressWarnings("unchecked")
            var dispatcher = (com.mojang.brigadier.CommandDispatcher<net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource>)
                internals.getMethod("getActiveDispatcher").invoke(null);
            if (dispatcher != null && dispatcher.getRoot().getChild("ground") == null) registerSetCommand(dispatcher);
        } catch (Throwable t) {
            // next join registers them anyway
        }
    }

    /**
     * /ground clear (user 2026-12-03: "give me a command /ground clear, that clears the ground of entities"): removes the
     * loose things lying about in this dimension -- dropped items, XP orbs, arrows / tridents and other projectiles.
     * Mobs (the cooker's chickens), players, armour stands, item frames, paintings, minecarts and boats stay.
     * Singleplayer on the integrated server (every loaded entity); on a server one /kill (needs permission).
     */
    public static void groundClear() {
        if (mc.level == null) return;
        if (mc.hasSingleplayerServer() && mc.getSingleplayerServer() != null) {
            var server = mc.getSingleplayerServer();
            var dimension = mc.level.dimension();
            server.execute(() -> {
                ServerLevel level = server.getLevel(dimension);
                if (level == null) return;
                java.util.Map<String, Integer> removed = new java.util.TreeMap<>();
                List<net.minecraft.world.entity.Entity> doomed = new ArrayList<>();
                for (net.minecraft.world.entity.Entity e : level.getAllEntities()) {
                    if (e instanceof net.minecraft.world.entity.item.ItemEntity
                        || e instanceof net.minecraft.world.entity.ExperienceOrb
                        || e instanceof net.minecraft.world.entity.projectile.Projectile) {
                        doomed.add(e);
                        removed.merge(net.minecraft.world.entity.EntityType.getKey(e.getType()).getPath(), 1, Integer::sum);
                    }
                }
                for (net.minecraft.world.entity.Entity e : doomed) e.discard();
                int n = doomed.size();
                mc.execute(() -> ChatUtils.info(n == 0 ? "The ground is already clear." : "Cleared the ground: %s.", removed));
            });
        } else if (mc.getConnection() != null) {
            mc.getConnection().sendCommand("kill @e[type=minecraft:item]");
            mc.getConnection().sendCommand("kill @e[type=minecraft:experience_orb]");
            mc.getConnection().sendCommand("kill @e[type=#minecraft:arrows]");
        }
    }

    private static void setCommand(String text) {
        if (mc.level == null) return;
        net.minecraft.core.HolderLookup<Block> blocks = mc.level.registryAccess().lookupOrThrow(Registries.BLOCK);
        BlockState state = parseBlock(text.strip(), blocks);
        if (state == null) {
            String withBlock = text.strip().contains("[") ? text.strip().replaceFirst("\\[", "_block[") : text.strip() + "_block";
            state = parseBlock(withBlock, blocks);
        }
        if (state == null) {
            ChatUtils.error("Unknown block (highlight)%s(default).", text.strip());
            return;
        }
        if (!fillSelection(state, "set")) ChatUtils.warning("Select two corners with the stick first.");
    }

    private static BlockState parseBlock(String text, net.minecraft.core.HolderLookup<Block> blocks) {
        try {
            return BlockStateParser.parseForBlock(blocks, text, false).blockState();
        } catch (Exception e) {
            return null;
        }
    }

    @SuppressWarnings({"unchecked", "rawtypes"})
    private static Object enumValue(Class<?> type, String name) {
        return Enum.valueOf((Class) type, name);
    }

    /** Where it goes: the air side of the block face under the crosshair, else 3 blocks ahead at the player's feet. */
    private static BlockPos target(Direction facing) {
        HitResult hit = mc.hitResult;
        if (hit instanceof BlockHitResult bhr && hit.getType() == HitResult.Type.BLOCK) {
            return bhr.getBlockPos().relative(bhr.getDirection());
        }
        return mc.player.blockPosition().relative(facing, 3);
    }

    /** Turn that brings the saved facing round to where the player faces now. */
    private static Rotation rotationFor(Direction built, Direction facing) {
        if (facing == built) return Rotation.NONE;
        if (facing == built.getClockWise()) return Rotation.CLOCKWISE_90;
        if (facing == built.getOpposite()) return Rotation.CLOCKWISE_180;
        return Rotation.COUNTERCLOCKWISE_90;
    }

    /** Same turn as BlockState.rotate / StructureTemplate, about the origin. */
    private static BlockPos rotate(BlockPos p, Rotation r) {
        return switch (r) {
            case CLOCKWISE_90 -> new BlockPos(-p.getZ(), p.getY(), p.getX());
            case CLOCKWISE_180 -> new BlockPos(-p.getX(), p.getY(), -p.getZ());
            case COUNTERCLOCKWISE_90 -> new BlockPos(p.getZ(), p.getY(), -p.getX());
            default -> p;
        };
    }

    /**
     * A palette entry as 26.3's NbtUtils.readBlockState wants it: {id, properties}. Litematica writes the old
     * {Name, Properties} -- read as-is, 26.3 finds no "id" and returns AIR for every entry (user 2026-12-03: "when pressing
     * b it says: cobblestone 2 is empty").
     */
    private static CompoundTag paletteEntry(CompoundTag e) {
        if (e.contains("id") || !e.contains("Name")) return e;
        CompoundTag t = new CompoundTag();
        t.putString("id", e.getStringOr("Name", "minecraft:air"));
        e.getCompound("Properties").ifPresent(p -> t.put("properties", p.copy()));
        return t;
    }

    /** Every non-air block of every region, as offsets from the schematic's min corner. */
    static List<Placed> read(CompoundTag root, HolderGetter<Block> blockLookup) {
        int version = root.getIntOr("Version", -1);
        if (version < 1 || version > 7) throw new IllegalArgumentException("Litematica version " + version + " not supported");

        CompoundTag regions = root.getCompoundOrEmpty("Regions");
        List<Placed> out = new ArrayList<>();
        for (String name : regions.keySet()) {
            CompoundTag region = regions.getCompoundOrEmpty(name);
            CompoundTag pos = region.getCompoundOrEmpty("Position");
            CompoundTag size = region.getCompoundOrEmpty("Size");
            int sx = size.getIntOr("x", 0), sy = size.getIntOr("y", 0), sz = size.getIntOr("z", 0);
            // A negative size runs from Position towards -axis: the region's min corner is Position + size + 1 there.
            int ox = pos.getIntOr("x", 0) + (sx < 0 ? sx + 1 : 0);
            int oy = pos.getIntOr("y", 0) + (sy < 0 ? sy + 1 : 0);
            int oz = pos.getIntOr("z", 0) + (sz < 0 ? sz + 1 : 0);
            sx = Math.abs(sx); sy = Math.abs(sy); sz = Math.abs(sz);

            ListTag paletteTag = region.getListOrEmpty("BlockStatePalette");
            BlockState[] palette = new BlockState[paletteTag.size()];
            for (int i = 0; i < palette.length; i++) palette[i] = NbtUtils.readBlockState(blockLookup, paletteEntry(paletteTag.getCompoundOrEmpty(i)));
            long[] data = region.getLongArray("BlockStates").orElse(new long[0]);
            if (palette.length == 0 || data.length == 0) continue;

            int bits = Math.max(2, 32 - Integer.numberOfLeadingZeros(palette.length - 1));
            long mask = (1L << bits) - 1;
            long volume = (long) sx * sy * sz;
            if (data.length * 64L < volume * bits) throw new IllegalArgumentException("region " + name + " is truncated");

            for (long i = 0; i < volume; i++) {
                long start = i * bits;
                int li = (int) (start >>> 6), off = (int) (start & 63);
                long value = data[li] >>> off;
                if (off + bits > 64) value |= data[li + 1] << (64 - off);
                int index = (int) (value & mask);
                if (index >= palette.length) continue;
                BlockState state = palette[index];
                if (state.isAir() || state.is(Blocks.STRUCTURE_VOID)) continue;

                int x = (int) (i % sx), z = (int) ((i / sx) % sz), y = (int) (i / ((long) sx * sz));
                out.add(new Placed(new BlockPos(ox + x, oy + y, oz + z), state));
            }
        }
        return out;
    }
}
