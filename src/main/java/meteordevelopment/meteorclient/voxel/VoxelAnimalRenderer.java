/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.math.Axis;
import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.entity.EntityRenderer;
import net.minecraft.client.renderer.entity.EntityRendererProvider;
import net.minecraft.client.renderer.entity.state.LivingEntityRenderState;
import net.minecraft.client.renderer.rendertype.RenderTypes;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.client.renderer.texture.OverlayTexture;
import net.minecraft.resources.Identifier;
import net.minecraft.util.Mth;
import net.minecraft.world.entity.LivingEntity;

/**
 * BitClient: draws a living entity as one of voxelbit's animated voxel animals (VoxelModels) -- the clip picked from
 * how it moves and what it is doing, the frame from how long it has been in that clip. Turned to its body's heading,
 * tipped over when it dies, red when hurt, shaded by the world's light like any mob.
 */
public abstract class VoxelAnimalRenderer<T extends LivingEntity> extends EntityRenderer<T, VoxelAnimalRenderer.State> {
    static final Identifier WHITE = MeteorClient.identifier("textures/entity/white.png");

    public static class State extends LivingEntityRenderState {
        public String species = "";
        public int clip = VoxelModels.IDLE;
        public double clipSeconds;
        public float voxel = 0.05f;
        /** Extra turn (degrees) for models whose head is at the other end; lying on its side (a fish out of water). */
        public float yawOffset;
        public boolean onSide;
    }

    protected VoxelAnimalRenderer(EntityRendererProvider.Context context, float shadow) {
        super(context);
        this.shadowRadius = shadow;
    }

    @Override
    public State createRenderState() {
        return new State();
    }

    /** The species (model folder), the size of a voxel in blocks, and the clip it should be in now. */
    protected abstract void choose(T entity, State state, double horizontalSpeed);

    /** The entity's own record of its clip (so the frame counts from when the clip began). */
    protected abstract int[] clipMemory(T entity);

    @Override
    public void extractRenderState(T entity, State state, float partialTicks) {
        super.extractRenderState(entity, state, partialTicks);
        state.bodyRot = Mth.rotLerp(partialTicks, entity.yBodyRotO, entity.yBodyRot);
        state.deathTime = entity.deathTime > 0 ? entity.deathTime + partialTicks : 0;
        state.hasRedOverlay = entity.hurtTime > 0 || entity.deathTime > 0;
        state.isBaby = entity.isBaby();
        double dx = entity.getX() - entity.xo, dz = entity.getZ() - entity.zo;
        this.choose(entity, state, Math.sqrt(dx * dx + dz * dz));

        // The frame: seconds since this clip began (remembered on the entity, client side).
        int[] mem = this.clipMemory(entity);
        float now = entity.tickCount + partialTicks;
        if (mem[0] != state.clip) {
            mem[0] = state.clip;
            mem[1] = Float.floatToIntBits(now);
        }
        state.clipSeconds = (now - Float.intBitsToFloat(mem[1])) / 20.0;
    }

    @Override
    public void submit(State state, PoseStack poseStack, SubmitNodeCollector collector, CameraRenderState camera) {
        VoxelModels.Species species = VoxelModels.get(state.species);
        if (species != null) {
            VoxelModels.Frame frame = species.clips[state.clip].at(state.clipSeconds);
            int overlay = OverlayTexture.pack(0.0F, state.hasRedOverlay);
            int light = state.lightCoords;
            float voxel = state.voxel; // (never scaled: every voxel 10 cm -- babies have models of their own, or none)

            poseStack.pushPose();
            poseStack.rotate(Axis.YP.rotationDegrees(180.0F - state.bodyRot + state.yawOffset));
            if (state.onSide) poseStack.rotate(Axis.ZP.rotationDegrees(90.0F));
            if (state.deathTime > 0) { // (vanilla's: tipped onto its side over the first second)
                float t = Math.min(1.0F, Mth.sqrt((state.deathTime - 1.0F) / 20.0F * 1.6F));
                poseStack.rotate(Axis.ZP.rotationDegrees(t * 90.0F));
            }
            collector.submitCustomGeometry(poseStack, RenderTypes.entityCutout(WHITE),
                (pose, buffer) -> VoxelModels.emit(species, frame, voxel, pose, buffer, light, overlay));
            poseStack.popPose();
        }
        super.submit(state, poseStack, collector, camera);
    }
}
