/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import net.minecraft.client.renderer.entity.EntityRendererProvider;
import net.minecraft.world.entity.animal.chicken.Chicken;

/**
 * BitClient: Minecraft's chickens drawn as voxelbit's (user 2026-12-02: "replace minecrafts chicken models with our
 * chicken models") -- the hen, and about one in four a rooster (by the chicken's UUID, so each keeps its look). A voxel
 * is voxelbit's 10 cm (0.1 block -- the 9-voxel hen 0.9 high); a chick is voxelbit's chick (6 voxels), at 10 cm too. Clip: run
 * when moving fast or flapping down through the air, walk when moving, else now and then pecking (graze) / standing.
 * Behaviour, sounds and eggs stay vanilla.
 */
public class VoxelChickenRenderer extends VoxelAnimalRenderer<Chicken> {
    public VoxelChickenRenderer(EntityRendererProvider.Context context) {
        super(context, 0.3F);
    }

    @Override
    protected void choose(Chicken chicken, State state, double speed) {
        boolean rooster = !chicken.isBaby() && (chicken.getUUID().getLeastSignificantBits() & 3L) == 0L;
        // (a chick is voxelbit's own chick -- user 12-02 "repaint the chicks too as our voxelbit chicks")
        state.species = chicken.isBaby() ? "chick" : rooster ? "rooster" : "chicken";
        state.voxel = 0.1f; // (voxelbit's 10 cm voxel, as the deer)
        if (!chicken.onGround() || speed > 0.12) state.clip = VoxelModels.RUN;
        else if (speed > 0.01) state.clip = VoxelModels.WALK;
        else {
            // (vanilla chickens have no "doing" -- a slow cycle by their UUID: mostly pecking, sometimes standing)
            long phase = (chicken.tickCount / 120 + (chicken.getUUID().getMostSignificantBits() & 7)) % 3;
            state.clip = phase == 2 ? VoxelModels.IDLE : VoxelModels.GRAZE;
        }
    }

    private static final java.util.Map<Chicken, int[]> MEMORY = new java.util.WeakHashMap<>();

    @Override
    protected int[] clipMemory(Chicken chicken) {
        return MEMORY.computeIfAbsent(chicken, k -> new int[] {-1, 0});
    }
}
