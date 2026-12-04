/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.systems.modules.movement;

import meteordevelopment.meteorclient.events.packets.PacketEvent;
import meteordevelopment.meteorclient.events.world.TickEvent;
import meteordevelopment.meteorclient.settings.BoolSetting;
import meteordevelopment.meteorclient.settings.EnumSetting;
import meteordevelopment.meteorclient.settings.Setting;
import meteordevelopment.meteorclient.settings.SettingGroup;
import meteordevelopment.meteorclient.systems.modules.Categories;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.meteorclient.systems.modules.Modules;
import meteordevelopment.orbit.EventHandler;
import meteordevelopment.orbit.EventPriority;
import net.minecraft.network.protocol.game.ServerboundAttackPacket;
import net.minecraft.network.protocol.game.ServerboundPlayerCommandPacket;

public class Sprint extends Module {
    private final SettingGroup sgGeneral = settings.getDefaultGroup();

    public enum Mode {
        Strict,
        Rage
    }

    public final Setting<Mode> mode = sgGeneral.add(new EnumSetting.Builder<Mode>()
        .name("sprint-mode")
        .description("What mode of sprinting.")
        .defaultValue(Mode.Strict)
        .build()
    );

    private final Setting<Boolean> keepSprint = sgGeneral.add(new BoolSetting.Builder()
        .name("keep-sprint")
        .description("Whether to keep sprinting after attacking.")
        .defaultValue(false)
        .build()
    );

    private final Setting<Boolean> unsprintOnHit = sgGeneral.add(new BoolSetting.Builder()
        .name("unsprint-on-hit")
        .description("Whether to stop sprinting before attacking, to ensure you get crits and sweep attacks.")
        .defaultValue(false)
        .build()
    );

    public final Setting<Boolean> unsprintInWater = sgGeneral.add(new BoolSetting.Builder()
        .name("unsprint-in-water")
        .description("Whether to stop sprinting when in water.")
        .defaultValue(true)
        .visible(() -> mode.get() == Mode.Rage)
        .build()
    );

    private final Setting<Boolean> permaSprint = sgGeneral.add(new BoolSetting.Builder()
        .name("sprint-while-stationary")
        .description("Sprint even when not moving.")
        .defaultValue(false)
        .visible(() -> mode.get() == Mode.Rage)
        .build()
    );

    public Sprint() {
        super(Categories.Movement, "sprint", "Automatically sprints.");
    }

    /**
     * BitClient: put a cancelled sprint back at the START of the tick too -- before the movement and before the client
     * tells the server. Something outside the movement rules can switch it off mid-tick (the server overwriting the
     * sprint flag, a sprint-hit); waiting for the end of the tick sent the server "stop" then "start" -> the stutter.
     */
    @EventHandler(priority = EventPriority.HIGH)
    private void onTickStart(TickEvent.Pre event) {
        if (mc.player == null || rageDryOnly()) return;
        if (baritoneDriving()) return;
        if (!mc.player.isSprinting() && shouldSprint()) mc.player.setSprinting(true);
    }

    @EventHandler(priority = EventPriority.HIGH)
    private void onTickMovement(TickEvent.Post event) {
        if (mc.player == null || rageDryOnly()) return;
        if (baritoneDriving()) return;

        boolean want = shouldSprint();

        // TEMP diagnostic (12-01, "the running sprint is stuttering off and on"): a tick where Minecraft cancelled the
        // sprint we set last tick -- with why. Remove once the stutter is understood.
        if (lastSet && want && !mc.player.isSprinting()) {
            long now = System.currentTimeMillis();
            if (now - lastLog > 200) {
                lastLog = now;
                meteordevelopment.meteorclient.MeteorClient.LOG.info(
                    "BitClient sprint: cancelled by Minecraft -- forward={} food={} collide={} minor={} shallow={} restricted={} usingItem={} sneaking={} screen={}",
                    mc.player.input.hasForwardImpulse(), mc.player.getFoodData().getFoodLevel(), mc.player.horizontalCollision,
                    mc.player.minorHorizontalCollision, mc.player.isInShallowWater(), mc.player.isMobilityRestricted(),
                    mc.player.isUsingItem(), mc.player.isShiftKeyDown(), mc.gui.screen() != null);
            }
        }

        mc.player.setSprinting(want);
        lastSet = want;
    }

    private boolean lastSet;
    private long lastLog;

    /**
     * BitClient: AUTO SPRINT SWIMS TOO (user 2026-12-03: "auto sprint doesnt seem to effect sprinting in water. swimming
     * in water. fix this"). The "unsprint-in-water" option -- on by default, and shown only in Rage mode -- was obeyed in
     * Strict mode as well, so the module let go the moment you touched water. It now applies to Rage only (where it is
     * shown); in Strict the sprint in water follows vanilla's own swim rules (see shouldSprint).
     */
    private boolean rageDryOnly() {
        return mode.get() == Mode.Rage && unsprintInWater.get() && mc.player.isInWater();
    }

    /**
     * BitClient: HANDS OFF WHILE BARITONE WALKS (user 2026-12-03: "the baritone bot just fell into lava"). Baritone
     * sprints or walks per step -- it walks the careful ones (a drop, a ledge, by lava) -- and this module set the
     * sprint back on every tick, at both ends of it, so the bot ran past its path ("FAR AWAY FROM PATH ... 3.77", then
     * the lava). While a path runs the sprint is Baritone's alone.
     */
    private static boolean baritoneDriving() {
        try {
            return meteordevelopment.meteorclient.pathing.PathManagers.get().isPathing();
        } catch (Throwable t) {
            return false;
        }
    }

    @EventHandler(priority = EventPriority.HIGH)
    private void onPacketSend(PacketEvent.Send event) {
        if (!unsprintOnHit.get()) return;
        if (!(event.packet instanceof ServerboundAttackPacket)) return;

        mc.getConnection().send(new ServerboundPlayerCommandPacket(mc.player, ServerboundPlayerCommandPacket.Action.STOP_SPRINTING));
        mc.player.setSprinting(false);
    }

    @EventHandler
    private void onPacketSent(PacketEvent.Sent event) {
        if (!unsprintOnHit.get() || !keepSprint.get()) return;
        if (!(event.packet instanceof ServerboundAttackPacket)) return;
        if (!shouldSprint() || mc.player.isSprinting()) return;

        mc.getConnection().send(new ServerboundPlayerCommandPacket(mc.player, ServerboundPlayerCommandPacket.Action.START_SPRINTING));
        mc.player.setSprinting(true);
    }

    public boolean shouldSprint() {
        if (mc.gui.screen() != null && !Modules.get().get(GUIMove.class).sprint.get()) return false;

        // BitClient: Strict = vanilla's own rule -- any forward input (LocalPlayer.hasForwardImpulse). Meteor required
        // zza > 0.8, but 26.x maps W+A / W+D onto a square (forward 0.707), so every strafe dropped the sprint and
        // releasing it picked it up again: the "random" on/off.
        boolean moving = mode.get() == Mode.Rage
            ? (Math.abs(mc.player.zza) + Math.abs(mc.player.xxa)) > (mc.player.isUnderWater() ? 1.0E-5F : 0.8)
            : mc.player.input.hasForwardImpulse();

        if (!moving) {
            if (mode.get() == Mode.Strict || !permaSprint.get()) return false;
        }

        // BitClient: vanilla's own rule (LocalPlayer.isSprintingPossible + shouldStopRunSprinting). Meteor's line here had
        // an operator-precedence slip -- `a && b && c ? x : y` -- so on foot it ignored shallow water and slowing effects:
        // Minecraft stopped the sprint there, this put it straight back, every tick -> the on/off stutter.
        boolean possible = !mc.player.isMobilityRestricted()
            && (mc.player.isPassenger()
                ? (mc.player.getVehicle().canSprint() && mc.player.getVehicle().isLocalInstanceAuthoritative())
                : (mc.player.getFoodData().hasEnoughFood() || mc.player.getAbilities().mayfly))
            // (BitClient, swimming: vanilla keeps a swim going at the surface -- shouldStopSwimSprinting passes "allowed in
            // shallow water" -- and only STARTS one under the surface, where updateSwimming turns the sprint into a swim.)
            && (mc.player.getAbilities().flying || mc.player.isSwimming() || !mc.player.isInShallowWater());
        boolean strictSprint = possible && (mc.player.isSwimming() || !mc.player.horizontalCollision || mc.player.minorHorizontalCollision);

        return isActive() && (mode.get() == Mode.Rage || strictSprint);
    }

    public boolean rageSprint() {
        return isActive() && mode.get() == Mode.Rage;
    }

    public boolean unsprintInWater() {
        return isActive() && unsprintInWater.get();
    }

    public boolean stopSprinting() {
        return !isActive() || !keepSprint.get();
    }
}
