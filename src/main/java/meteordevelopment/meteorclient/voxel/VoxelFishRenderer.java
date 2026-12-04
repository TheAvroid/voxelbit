/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import net.minecraft.client.renderer.entity.EntityRendererProvider;
import net.minecraft.world.entity.animal.fish.AbstractFish;

/**
 * BitClient: Minecraft's cod and salmon drawn as voxelbit's (user 2026-12-02: "replace the salmon and cod models with
 * our own") -- life/cod_wm and life/salmon_wm, the ones voxelbit's lakes swim (ai/lake.cpp: "the WildMesh trout in
 * their coats"; NOT the 2.7 m *_hq bakes -- user 12-02: "your using the wrong salmon and cod models ... they should be
 * much smaller"), at its 10 cm voxel: 0.9 blocks long. In water: swim when moving, run when darting, idle when still;
 * out of water: on its side, flapping.
 */
public class VoxelFishRenderer<T extends AbstractFish> extends VoxelAnimalRenderer<T> {
    private final String species;
    private final java.util.Map<T, int[]> memory = new java.util.WeakHashMap<>();

    public VoxelFishRenderer(EntityRendererProvider.Context context, String species) {
        super(context, 0.4F);
        this.species = species;
    }

    @Override
    protected void choose(T fish, State state, double speed) {
        state.species = this.species;
        state.voxel = 0.1f;
        state.yawOffset = 0.0F; // (the _wm trout face as the land animals do)
        state.onSide = !fish.isInWater();
        if (state.onSide || speed > 0.08) state.clip = VoxelModels.RUN;   // (flapping on land, or darting)
        else if (speed > 0.01) state.clip = VoxelModels.WALK;          // (its swim)
        else state.clip = VoxelModels.IDLE;
    }

    @Override
    protected int[] clipMemory(T fish) {
        return this.memory.computeIfAbsent(fish, k -> new int[] {-1, 0});
    }
}
