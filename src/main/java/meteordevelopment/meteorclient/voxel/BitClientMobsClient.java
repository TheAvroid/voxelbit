/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.fabric.api.client.rendering.v1.EntityRendererRegistry;
import net.minecraft.world.entity.EntityTypes;

/**
 * BitClient's animals: voxelbit's chicken (hen / rooster / chick), cod and salmon in place of Minecraft's, every voxel
 * 10 cm. (Taken out again 12-02: the deer -- "remove the deer actually" -- and the cow -- "restore the cows to the
 * original mobs".)
 */
public class BitClientMobsClient implements ClientModInitializer {
    @Override
    public void onInitializeClient() {
        GamemodeShortcuts.register(); // (/survival, /creative)
        EntityRendererRegistry.register(EntityTypes.CHICKEN, VoxelChickenRenderer::new);
        EntityRendererRegistry.register(EntityTypes.COD, c -> new VoxelFishRenderer<>(c, "cod_wm"));
        EntityRendererRegistry.register(EntityTypes.SALMON, c -> new VoxelFishRenderer<>(c, "salmon_wm"));
        VoxelModels.preload("chicken", "rooster", "chick", "cod_wm", "salmon_wm");
    }
}
