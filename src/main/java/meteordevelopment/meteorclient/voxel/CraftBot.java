/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import baritone.api.BaritoneAPI;
import baritone.api.IBaritone;
import baritone.api.pathing.goals.GoalGetToBlock;
import meteordevelopment.meteorclient.MeteorClient;
import meteordevelopment.meteorclient.utils.player.ChatUtils;
import meteordevelopment.meteorclient.utils.player.FindItemResult;
import meteordevelopment.meteorclient.utils.player.InvUtils;
import meteordevelopment.meteorclient.utils.world.BlockUtils;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.tags.ItemTags;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.inventory.AbstractContainerMenu;
import net.minecraft.world.inventory.ContainerInput;
import net.minecraft.world.inventory.CraftingMenu;
import net.minecraft.world.inventory.Slot;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.phys.BlockHitResult;
import net.minecraft.world.phys.Vec3;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.function.Predicate;

import static meteordevelopment.meteorclient.MeteorClient.mc;

/**
 * /craft pickaxe -- THE BOT MAKES IT FROM SCRATCH (user 2026-12-03: "if I type /craft pickaxe, the bot understands its
 * current positioning, what items it has, and if it doesnt have the wood for example, will break trees, collect the
 * wood, craft planks from the wood, craft a crafting bench, craft sticks, craft the wood pick, mine stone, then finally,
 * stone pickaxe").
 * <p>
 * Every step is re-planned from the inventory as it is NOW (nothing is assumed): what is already there is used, only
 * what is missing is gathered. One step at a time, in order:
 * <ol>
 * <li>planks short -> logs into planks (2x2 grid); no logs -> Baritone cuts the nearest trees (exactly enough)</li>
 * <li>sticks short -> sticks</li>
 * <li>no crafting table in reach, in the bag or known nearby -> craft one</li>
 * <li>no pickaxe that mines stone -> a wooden pickaxe at a table (placed beside you, or the one in reach / walked to)</li>
 * <li>fewer than 3 cobblestone (or cobbled deepslate / blackstone) -> Baritone mines stone with the pickaxe</li>
 * <li>a stone pickaxe at the table (walks back to the one it placed if mining took it away)</li>
 * </ol>
 * Crafting is done with inventory clicks (one item per grid square, the result shift-taken) so it needs no unlocked
 * recipes. /craft stop -- or Baritone's /stop -- ends it.
 */
public final class CraftBot {
    private CraftBot() {}

    private static final Predicate<ItemStack> LOG = s -> s.is(ItemTags.LOGS);
    private static final Predicate<ItemStack> PLANK = s -> s.is(ItemTags.PLANKS);
    private static final Predicate<ItemStack> STICK = s -> s.is(Items.STICK);
    private static final Predicate<ItemStack> STONE = s -> s.is(ItemTags.STONE_TOOL_MATERIALS);
    private static final Predicate<ItemStack> PICK = s -> s.is(ItemTags.PICKAXES);
    private static final Predicate<ItemStack> TABLE = s -> s.is(Items.CRAFTING_TABLE);

    private static final int IDLE = 0, PLAN = 1, MINING = 2, OPENING = 3, RESULT = 4, WALKING = 5, WAIT = 6;

    private static int state = IDLE;
    private static boolean stoneTarget;  // a stone tool (else wooden)
    private static int tool;             // index into TOOLS
    private static int startCount;       // how many of the target were in the bag at the start (done = one more)
    private static int timer;            // ticks left in the current wait / give-up time
    private static int tries;            // re-tries of the same step before giving up
    private static String lastStep = "";
    private static BlockPos tablePos;    // the table it last used / placed (walked back to)

    // the craft in hand
    private static boolean big;
    private static int[] grid;
    private static List<Predicate<ItemStack>> kinds;
    private static int perSlot;
    private static String craftWhat;

    // the mining in hand
    private static Predicate<ItemStack> mineKind;
    private static int mineNeed;
    private static String mineWhat;

    // ---------------------------------------------------------------------------------------------------------------
    // The command

    /**
     * EVERY STONE AND WOODEN TOOL (user 2026-12-03: "create commands for all the stone tools. /craft stone_axe for
     * example" / "without the _"): /craft stone axe, /craft wooden sword ... -- a bare /craft axe is the stone one.
     * Each tool's 3x3 shape: its grid squares, the material ones first, then the sticks.
     */
    // (methods, not static tables: a live swap does not run a new static initializer)
    private static String[] TOOLS() {
        return new String[]{"pickaxe", "axe", "shovel", "hoe", "sword"};
    }

    private static int[] SHAPE(int t) {
        return switch (t) {
            case 0 -> new int[]{1, 2, 3, 5, 8};   // pickaxe: MMM / .S. / .S.
            case 1 -> new int[]{1, 2, 4, 5, 8};   // axe:     MM. / MS. / .S.
            case 2 -> new int[]{2, 5, 8};         // shovel:  .M. / .S. / .S.
            case 3 -> new int[]{1, 2, 5, 8};      // hoe:     MM. / .S. / .S.
            case 5 -> new int[]{1, 2, 3, 4, 6, 7, 8, 9}; // furnace: MMM / M.M / MMM
            default -> new int[]{2, 5, 8};        // sword:   .M. / .M. / .S.
        };
    }

    private static int MATS(int t) {
        return switch (t) {
            case 0, 1 -> 3;
            case 2 -> 1;
            case 5 -> 8;
            default -> 2;
        };
    }

    /** /craft's tab suggestions. */
    public static List<String> what() {
        List<String> w = new ArrayList<>();
        for (String t : TOOLS()) w.add("stone " + t);
        for (String t : TOOLS()) w.add("wooden " + t);
        w.add("furnace");
        w.add("stop");
        return w;
    }

    public static void command(String arg) {
        String a = arg.trim().toLowerCase(java.util.Locale.ROOT).replace('_', ' ').replaceAll("\\s+", " ");
        if (a.equals("furnace")) {
            start(true, FURNACE);
            return;
        }
        if (a.equals("stop") || a.equals("cancel")) {
            stop("Stopped.");
            return;
        }
        boolean wood = a.startsWith("wooden ") || a.startsWith("wood ");
        String name = a.replaceFirst("^(stone|wooden|wood) ", "");
        if (name.equals("pick")) name = "pickaxe";
        for (int i = 0; i < TOOLS().length; i++) {
            if (TOOLS()[i].equals(name)) {
                start(!wood, i);
                return;
            }
        }
        say("I can make any stone or wooden tool: /craft stone pickaxe, stone axe, stone shovel, stone hoe, stone sword (or wooden ...). /craft stop ends it.");
    }

    /**
     * /craft furnace (user 2026-12-03: "if it doesnt have cobblestone, it mines cobblestone, if it doesnt have a pick,
     * then it does what it needs to do to craft a stone pickaxe, etc"): 8 cobblestone in a ring at the table. With no
     * pickaxe at all at the start, a STONE pickaxe is made on the way (wooden pick -> 11 stone -> stone pick -> furnace).
     */
    private static final int FURNACE = 5;
    private static boolean stonePickFirst; // (decided at the start: the wooden pick made on the way would otherwise count)

    private static void start(boolean stone, int which) {
        if (mc.player == null) return;
        stoneTarget = stone;
        tool = which;
        stonePickFirst = which == FURNACE && count(PICK) == 0;
        startCount = count(s -> s.is(targetItem()));
        state = PLAN;
        tries = 0;
        lastStep = "";
        say("Making a " + label() + " -- only what's missing: logs, planks, sticks, a table" + (stone ? ", a wooden pick if you have none, stone" : "")
            + (stonePickFirst ? ", a stone pickaxe" : "") + ", then the " + (which == FURNACE ? "furnace" : TOOLS()[which]) + ".");
    }

    private static net.minecraft.world.item.Item targetItem() {
        if (tool == FURNACE) return Items.FURNACE;
        return BuiltInRegistries.ITEM.getValue(net.minecraft.resources.Identifier.withDefaultNamespace((stoneTarget ? "stone_" : "wooden_") + TOOLS()[tool]));
    }

    /** The tool's shape filled with a material: the first MATS squares that, the rest sticks. */
    private static List<Predicate<ItemStack>> recipe(int t, Predicate<ItemStack> mat) {
        List<Predicate<ItemStack>> k = new ArrayList<>();
        for (int i = 0; i < SHAPE(t).length; i++) k.add(i < MATS(t) ? mat : STICK);
        return k;
    }

    /** From Baritone's /stop too (BuildPlacer). */
    public static void stop(String why) {
        if (state == IDLE) return;
        state = IDLE;
        cancelBaritone();
        if (mc.player != null && mc.player.containerMenu instanceof CraftingMenu) mc.player.closeContainer();
        if (why != null) say(why);
    }

    public static boolean running() {
        return state != IDLE;
    }

    private static String label() {
        if (tool == FURNACE) return "furnace";
        return (stoneTarget ? "stone " : "wooden ") + TOOLS()[tool];
    }

    // ---------------------------------------------------------------------------------------------------------------
    // The tick

    public static void tick() {
        if (state == IDLE) return;
        if (mc.player == null || mc.level == null) {
            state = IDLE;
            return;
        }
        if (mc.player.isDeadOrDying()) {
            stop("Stopped -- you died.");
            return;
        }
        try {
            switch (state) {
                case PLAN -> plan();
                case MINING -> mining();
                case OPENING -> opening();
                case RESULT -> result();
                case WALKING -> walking();
                case WAIT -> {
                    if (--timer <= 0) state = PLAN;
                }
                default -> {}
            }
        } catch (Throwable t) {
            MeteorClient.LOG.warn("BitClient: /craft failed", t);
            stop("Stopped -- something went wrong (in the log).");
        }
    }

    private static void plan() {
        int logs = count(LOG), planks = count(PLANK), sticks = count(STICK), stone = count(STONE);
        boolean anyPick = count(PICK) > 0;
        int mats = MATS(tool);
        int toolSticks = SHAPE(tool).length - mats;

        if (count(s -> s.is(targetItem())) > startCount) {
            state = IDLE;
            say("Done -- " + label() + " made.");
            return;
        }

        // a stone tool needs stone, and stone needs a pickaxe: a wooden one first when there is none
        boolean needStonePick = stonePickFirst && count(s -> s.is(Items.STONE_PICKAXE)) == 0;
        int stoneNeed = (stoneTarget ? mats : 0) + (needStonePick ? 3 : 0);
        boolean needWood = stone < stoneNeed && !anyPick;
        int sticksNeed = (needWood ? 2 : 0) + (needStonePick ? 2 : 0) + toolSticks;
        boolean tableKnown = tableNear() != null || count(TABLE) > 0 || knownTable() != null;
        int planksNeed = (needWood ? 3 : 0) + (stoneTarget ? 0 : mats) + (tableKnown ? 0 : 4)
            + 2 * ceilDiv(Math.max(0, sticksNeed - sticks), 4);

        // 1. planks
        if (planks < planksNeed) {
            int logsNeed = ceilDiv(planksNeed - planks, 4);
            if (logs > 0) {
                FindItemResult f = InvUtils.find(LOG);
                int stack = mc.player.getInventory().getItem(f.slot()).getCount();
                craftSmall("planks", new int[]{1}, List.of(LOG), Math.min(logsNeed, stack));
                return;
            }
            mine("logs", LOG, logsNeed, logNames());
            return;
        }
        // 2. sticks
        if (sticks < sticksNeed) {
            craftSmall("sticks", new int[]{1, 3}, List.of(PLANK, PLANK), 1);
            return;
        }
        // 3. a table
        if (!tableKnown) {
            craftSmall("a crafting table", new int[]{1, 2, 3, 4}, List.of(PLANK, PLANK, PLANK, PLANK), 1);
            return;
        }
        // 4. the wooden pickaxe
        if (needWood) {
            craftBig("a wooden pickaxe", SHAPE(0), recipe(0, PLANK));
            return;
        }
        // 5. stone
        if (stone < stoneNeed) {
            if (!pickInHotbar()) return;
            mine("stone", STONE, stoneNeed - stone, "stone", "deepslate");
            return;
        }
        // 5b. the stone pickaxe on the way (the furnace, started with no pickaxe)
        if (needStonePick) {
            craftBig("a stone pickaxe", SHAPE(0), recipe(0, STONE));
            return;
        }
        // 6. the tool
        craftBig("a " + label(), SHAPE(tool), recipe(tool, stoneTarget ? STONE : PLANK));
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Mining (Baritone)

    private static void mine(String what, Predicate<ItemStack> kind, int more, String... names) {
        mineKind = kind;
        mineNeed = count(kind) + more;
        mineWhat = what;
        step("Getting " + more + " " + (more == 1 && what.equals("logs") ? "log" : what) + (what.equals("logs") ? " -- cutting the nearest trees" : " -- digging"));
        baritone().getMineProcess().mineByName(0, names);
        state = MINING;
        timer = 0;
    }

    private static void mining() {
        IBaritone b = baritone();
        if (count(mineKind) >= mineNeed) {
            cancelBaritone();
            wait(10); // (the last drop picked up, the inventory synced)
            return;
        }
        if (b.getMineProcess().isActive()) {
            timer = 0;
            return;
        }
        if (++timer > 40) stop("Stopped -- Baritone isn't mining " + mineWhat + " any more (none found near, or /stop).");
    }

    private static String[] logNames() {
        List<String> names = new ArrayList<>();
        for (var id : BuiltInRegistries.BLOCK.keySet()) {
            String p = id.getPath();
            if (id.getNamespace().equals("minecraft") && p.endsWith("_log") && !p.startsWith("stripped_")) names.add(p);
        }
        return names.toArray(new String[0]);
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Crafting

    /** 2x2, in the inventory's own grid (no screen). */
    private static void craftSmall(String what, int[] slots, List<Predicate<ItemStack>> k, int each) {
        if (mc.player.containerMenu != mc.player.inventoryMenu) mc.player.closeContainer();
        big = false;
        grid = slots;
        kinds = k;
        perSlot = each;
        craftWhat = what;
        step("Crafting " + what);
        fillGrid();
    }

    /** 3x3 at a crafting table: in reach -> open; in the bag -> place; known -> walk. */
    private static void craftBig(String what, int[] shape, List<Predicate<ItemStack>> k) {
        big = true;
        grid = shape;
        kinds = k;
        perSlot = 1;
        craftWhat = what;

        BlockPos t = tableNear();
        if (t != null) {
            tablePos = t;
            step("Crafting " + what);
            mc.gameMode.useItemOn(mc.player, InteractionHand.MAIN_HAND, new BlockHitResult(Vec3.atCenterOf(t), Direction.UP, t, false));
            state = OPENING;
            timer = 40;
            return;
        }
        if (count(TABLE) > 0) {
            placeTable();
            return;
        }
        BlockPos known = knownTable();
        if (known != null) {
            step("Walking back to the crafting table");
            baritone().getCustomGoalProcess().setGoalAndPath(new GoalGetToBlock(known));
            state = WALKING;
            timer = 0;
            return;
        }
        state = PLAN; // (lost the table: the plan crafts another)
    }

    private static void opening() {
        if (mc.player.containerMenu instanceof CraftingMenu) {
            fillGrid();
            return;
        }
        if (--timer <= 0) retry("the crafting table didn't open");
    }

    /** Each grid square: pick up a stack, right-click N into the square, put the rest back. */
    private static void fillGrid() {
        AbstractContainerMenu menu = mc.player.containerMenu;
        int gridEnd = big ? 10 : 5;
        for (int i = 0; i < grid.length; i++) {
            int src = findSlot(menu, kinds.get(i), gridEnd);
            if (src < 0) {
                clearGrid(menu, gridEnd);
                retry("ran short of something for " + craftWhat);
                return;
            }
            click(menu, src, 0, ContainerInput.PICKUP);
            int n = Math.min(perSlot, menu.getCarried().getCount());
            for (int j = 0; j < n; j++) click(menu, grid[i], 1, ContainerInput.PICKUP);
            if (!menu.getCarried().isEmpty()) click(menu, src, 0, ContainerInput.PICKUP);
        }
        state = RESULT;
        timer = 40;
    }

    private static void result() {
        AbstractContainerMenu menu = mc.player.containerMenu;
        int gridEnd = big ? 10 : 5;
        if (big != (menu instanceof CraftingMenu)) {
            retry("the crafting screen closed");
            return;
        }
        if (menu.getSlot(0).hasItem()) {
            click(menu, 0, 0, ContainerInput.QUICK_MOVE);
            clearGrid(menu, gridEnd);
            if (big) mc.player.closeContainer();
            tries = 0;
            wait(5);
            return;
        }
        if (--timer <= 0) {
            clearGrid(menu, gridEnd);
            if (big) mc.player.closeContainer();
            retry("the recipe for " + craftWhat + " gave nothing");
        }
    }

    private static void clearGrid(AbstractContainerMenu menu, int gridEnd) {
        if (!menu.getCarried().isEmpty()) {
            int empty = findSlot(menu, ItemStack::isEmpty, gridEnd);
            if (empty >= 0) click(menu, empty, 0, ContainerInput.PICKUP);
        }
        for (int i = 1; i < gridEnd; i++) if (menu.getSlot(i).hasItem()) click(menu, i, 0, ContainerInput.QUICK_MOVE);
    }

    /** A slot of the player's own bag (main + hotbar) in this menu, past the grid, holding `kind`. Hotbar last. */
    private static int findSlot(AbstractContainerMenu menu, Predicate<ItemStack> kind, int gridEnd) {
        for (int i = gridEnd; i < menu.slots.size(); i++) {
            Slot s = menu.slots.get(i);
            if (!(s.container instanceof Inventory) || s.getContainerSlot() >= 36) continue;
            if (kind.test(s.getItem())) return i;
        }
        return -1;
    }

    private static void click(AbstractContainerMenu menu, int slot, int button, ContainerInput type) {
        mc.gameMode.handleContainerInput(menu.containerId, slot, button, type, mc.player);
    }

    // ---------------------------------------------------------------------------------------------------------------
    // The table

    private static void placeTable() {
        FindItemResult hot = InvUtils.findInHotbar(TABLE);
        if (!hot.found()) {
            toHotbar(TABLE);
            wait(3);
            return;
        }
        BlockPos feet = mc.player.blockPosition();
        List<BlockPos> spots = new ArrayList<>();
        for (int dy = 0; dy >= -1; dy--)
            for (int dx = -2; dx <= 2; dx++)
                for (int dz = -2; dz <= 2; dz++) {
                    if (dx == 0 && dz == 0) continue;
                    BlockPos p = feet.offset(dx, dy, dz);
                    if (!BlockUtils.canPlace(p, true) || BlockUtils.getPlaceSide(p) == null) continue;
                    if (!mc.level.getBlockState(p.below()).isSolidRender()) continue; // (stands on the ground)
                    if (Vec3.atCenterOf(p).distanceTo(mc.player.getEyePosition()) > reach()) continue;
                    spots.add(p);
                }
        spots.sort(Comparator.comparingDouble(p -> p.distToCenterSqr(mc.player.position())));
        if (spots.isEmpty()) {
            retry("no room beside you to put the crafting table down");
            return;
        }
        step("Putting the crafting table down");
        BlockPos p = spots.get(0);
        BlockUtils.place(p, hot, true, 50, true, true, true);
        tablePos = p;
        wait(6);
    }

    private static void walking() {
        if (tableNear() != null) {
            cancelBaritone();
            state = PLAN;
            return;
        }
        if (baritone().getCustomGoalProcess().isActive()) {
            timer = 0;
            return;
        }
        if (++timer > 40) {
            tablePos = null; // (unreachable -- the plan makes another)
            state = PLAN;
        }
    }

    /** A crafting table within reach of your hands (the one it used last first). */
    private static BlockPos tableNear() {
        Vec3 eye = mc.player.getEyePosition();
        if (tablePos != null && isTable(tablePos) && Vec3.atCenterOf(tablePos).distanceTo(eye) <= reach()) return tablePos;
        BlockPos c = mc.player.blockPosition();
        BlockPos best = null;
        double bd = Double.MAX_VALUE;
        for (int dx = -5; dx <= 5; dx++)
            for (int dy = -3; dy <= 4; dy++)
                for (int dz = -5; dz <= 5; dz++) {
                    BlockPos p = c.offset(dx, dy, dz);
                    if (!isTable(p)) continue;
                    double d = Vec3.atCenterOf(p).distanceTo(eye);
                    if (d <= reach() && d < bd) {
                        bd = d;
                        best = p;
                    }
                }
        return best;
    }

    /** The table it used / placed, still standing and within walking distance. */
    private static BlockPos knownTable() {
        if (tablePos == null || !mc.level.isLoaded(tablePos) || !isTable(tablePos)) return null;
        return tablePos.distToCenterSqr(mc.player.position()) < 160 * 160 ? tablePos : null;
    }

    private static boolean isTable(BlockPos p) {
        return mc.level.getBlockState(p).is(Blocks.CRAFTING_TABLE);
    }

    private static double reach() {
        return mc.player.blockInteractionRange() - 0.3;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // Bits

    /** Baritone picks its tools from the hotbar only. */
    private static boolean pickInHotbar() {
        if (InvUtils.findInHotbar(PICK).found()) return true;
        toHotbar(PICK);
        wait(3);
        return false;
    }

    private static void toHotbar(Predicate<ItemStack> kind) {
        FindItemResult any = InvUtils.find(kind);
        if (!any.found()) return;
        int to = 8;
        for (int i = 0; i < 9; i++) {
            if (mc.player.getInventory().getItem(i).isEmpty()) {
                to = i;
                break;
            }
        }
        InvUtils.move().from(any.slot()).toHotbar(to);
    }

    /** Main bag + hotbar + offhand (not armour, not the crafting grid). */
    private static int count(Predicate<ItemStack> kind) {
        int n = 0;
        Inventory inv = mc.player.getInventory();
        for (int i = 0; i < 36; i++) {
            ItemStack s = inv.getItem(i);
            if (kind.test(s)) n += s.getCount();
        }
        if (kind.test(mc.player.getOffhandItem())) n += mc.player.getOffhandItem().getCount();
        return n;
    }

    private static void retry(String why) {
        if (++tries > 3) {
            stop("Stopped -- " + why + ".");
            return;
        }
        MeteorClient.LOG.info("BitClient /craft: retry ({}): {}", tries, why);
        wait(10);
    }

    private static void wait(int ticks) {
        timer = ticks;
        state = WAIT;
    }

    private static void step(String s) {
        if (s.equals(lastStep)) return;
        lastStep = s;
        say(s + "...");
    }

    private static void say(String s) {
        ChatUtils.info("%s", "Craft: " + s);
    }

    private static void cancelBaritone() {
        try {
            IBaritone b = baritone();
            b.getMineProcess().cancel();
            b.getPathingBehavior().cancelEverything();
        } catch (Throwable ignored) {
        }
    }

    private static IBaritone baritone() {
        return BaritoneAPI.getProvider().getPrimaryBaritone();
    }

    private static int ceilDiv(int a, int b) {
        return (a + b - 1) / b;
    }
}
