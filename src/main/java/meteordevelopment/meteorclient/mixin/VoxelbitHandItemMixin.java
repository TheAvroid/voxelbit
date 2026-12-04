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
import net.minecraft.client.renderer.FirstPersonHandsAndItemsRenderer;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

/**
 * BitClient: the stone pick in first person is held as voxelbit holds it, at the pose on the L panel
 * (VoxelHeldPose / HandItemScreen) -- applied here, live, where Minecraft draws the item in the hand; the model's own
 * first-person transform is neutral so nothing is applied twice.
 */
@Mixin(FirstPersonHandsAndItemsRenderer.class)
public abstract class VoxelbitHandItemMixin {
    @WrapOperation(method = "submitArmWithItem", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/renderer/item/ItemStackRenderState;submit(Lcom/mojang/blaze3d/vertex/PoseStack;Lnet/minecraft/client/renderer/SubmitNodeCollector;III)V"))
    private void bitclient$voxelbitHold(ItemStackRenderState state, PoseStack poseStack, SubmitNodeCollector collector, int light, int overlay, int outline,
                                        Operation<Void> original, @Local(argsOnly = true) ItemStack itemStack, @Local(argsOnly = true) InteractionHand hand) {
        if (!itemStack.is(Items.STONE_PICKAXE)) {
            original.call(state, poseStack, collector, light, overlay, outline);
            return;
        }
        boolean left = (hand == InteractionHand.MAIN_HAND) == (net.minecraft.client.Minecraft.getInstance().options.mainHand().get() == net.minecraft.world.entity.HumanoidArm.LEFT);
        poseStack.pushPose();
        VoxelHeldPose.apply(poseStack, left);
        original.call(state, poseStack, collector, light, overlay, outline);
        poseStack.popPose();
    }
}
