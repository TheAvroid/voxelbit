/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import meteordevelopment.meteorclient.utils.render.VoxelbitMenuScale;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.OptionsList;
import net.minecraft.client.gui.screens.Screen;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.List;

/**
 * BitClient: an options row's pills 25% smaller, placed on the smaller grid -- vanilla puts column i at
 * width/2 - 155 + 160 i; here width/2 - 116 + 120 i (VoxelbitMenuScale).
 */
@Mixin(targets = "net.minecraft.client.gui.components.OptionsList$Entry")
public abstract class VoxelbitOptionsEntryMixin {
    @Shadow @Final private List<OptionsList.OptionInstanceWidget> children;
    @Shadow @Final private Screen screen;

    @Inject(method = "<init>", at = @At("TAIL"))
    private void bitclient$smallerPills(CallbackInfo ci) {
        for (OptionsList.OptionInstanceWidget c : children) VoxelbitMenuScale.shrink(c.widget());
    }

    @WrapOperation(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/components/AbstractWidget;setPosition(II)V"))
    private void bitclient$smallerGrid(AbstractWidget w, int x, int y, Operation<Void> original) {
        int column = Math.round((x - (screen.width / 2 - 155)) / 160f);
        original.call(w, screen.width / 2 - VoxelbitMenuScale.HALF + column * VoxelbitMenuScale.STEP, y);
    }
}
