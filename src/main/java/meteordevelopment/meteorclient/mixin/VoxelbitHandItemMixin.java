/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.llamalad7.mixinextras.sugar.Local;
import com.mojang.blaze3d.vertex.PoseStack;
import meteordevelopment.meteorclient.voxel.VoxelHeldPose;
import meteordevelopment.meteorclient.voxel.VoxelbitSwing;
import net.minecraft.client.renderer.FirstPersonHandsAndItemsRenderer;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.state.level.PlayerRenderState;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * BitClient: the stone pick in first person is held as voxelbit holds it, at the pose on the L panel
 * (VoxelHeldPose / HandItemScreen) -- applied here, live, where Minecraft draws the item in the hand; the model's own
 * first-person transform is neutral so nothing is applied twice.
 * <p>
 * AND SWUNG AS VOXELBIT SWINGS (user 2026-12-03: "can you adjust the mining animation on bitclient to match voxelbit"):
 * Minecraft's item swing (swingArm) and the bare arm's are replaced by {@link VoxelbitSwing} -- the 570 ms chop, whole
 * swings chained while the button is held.
 */
@Mixin(FirstPersonHandsAndItemsRenderer.class)
public abstract class VoxelbitHandItemMixin {
    /** Minecraft's item swing: off -- the voxelbit one goes on where the item is drawn (below). */
    @Inject(method = "swingArm", at = @At("HEAD"), cancellable = true)
    private void bitclient$noVanillaSwing(float animation, PoseStack poseStack, int invert, HumanoidArm arm, CallbackInfo ci) {
        ci.cancel();
    }

    @WrapOperation(method = "submitArmWithItem", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/renderer/item/ItemStackRenderState;submit(Lcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/SubmitNodeCollector;III)V"))
    private void bitclient$voxelbitHold(ItemStackRenderState state, PoseStack poseStack, SubmitNodeCollector collector, int light, int overlay, int outline,
                                        Operation<Void> original, @Local(argsOnly = true) ItemStack itemStack, @Local(argsOnly = true) InteractionHand hand,
                                        @Local(argsOnly = true, name = "attack") float attack) {
        boolean left = (hand == InteractionHand.MAIN_HAND) == (net.minecraft.client.Minecraft.getInstance().options.mainHand().get() == HumanoidArm.LEFT);
        poseStack.pushPose();
        if (hand == InteractionHand.MAIN_HAND) {
            VoxelbitSwing.observe(attack);
            VoxelbitSwing.apply(poseStack, left ? -1 : 1, 0.56f);
        }
        if (itemStack.is(Items.STONE_PICKAXE)) VoxelHeldPose.apply(poseStack, left);
        original.call(state, poseStack, collector, light, overlay, outline);
        poseStack.popPose();
    }

    /** The bare arm (mining by hand): Minecraft's punch off, the same chop about the hand instead. */
    @WrapOperation(method = "submitArmWithItem", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/renderer/FirstPersonHandsAndItemsRenderer;renderPlayerArm(Lcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/SubmitNodeCollector;IFFLnet/minecraft/world/entity/HumanoidArm;Lnet/minecraft/client/renderer/state/level/PlayerRenderState;)V"))
    private void bitclient$voxelbitArm(FirstPersonHandsAndItemsRenderer self, PoseStack poseStack, SubmitNodeCollector collector, int light, float inverseArmHeight,
                                       float attack, HumanoidArm arm, PlayerRenderState playerState, Operation<Void> original) {
        VoxelbitSwing.observe(attack);
        int invert = arm == HumanoidArm.LEFT ? -1 : 1;
        float px = invert * 0.64f, py = -0.6f - 0.6f * inverseArmHeight, pz = -0.72f; // (where renderPlayerArm puts the hand)
        poseStack.pushPose();
        poseStack.translate(px, py, pz);
        VoxelbitSwing.apply(poseStack, invert, 0.64f);
        poseStack.translate(-px, -py, -pz);
        original.call(self, poseStack, collector, light, inverseArmHeight, 0.0f, arm, playerState);
        poseStack.popPose();
    }
}
