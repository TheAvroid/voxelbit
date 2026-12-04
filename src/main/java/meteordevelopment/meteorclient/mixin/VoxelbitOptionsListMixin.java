/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.VoxelbitMenuScale;
import net.minecraft.client.gui.components.OptionsList;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.Constant;
import org.spongepowered.asm.mixin.injection.ModifyConstant;

/** BitClient: the options list's rows 25 -> 19 and its row width 310 -> 232, for the 25% smaller pills (VoxelbitMenuScale). */
@Mixin(OptionsList.class)
public abstract class VoxelbitOptionsListMixin {
    @ModifyConstant(method = "<init>", constant = @Constant(intValue = 25))
    private static int bitclient$rowHeight(int h) {
        return VoxelbitMenuScale.ROW;
    }

    @ModifyConstant(method = "getRowWidth", constant = @Constant(intValue = 310))
    private int bitclient$rowWidth(int w) {
        return VoxelbitMenuScale.BIG;
    }
}
