/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.llamalad7.mixinextras.sugar.Local;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.components.ChatComponent;
import net.minecraft.client.multiplayer.chat.GuiMessage;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

/**
 * BitClient: each chat line's dark background ends just past its own text (4 px each side) instead of running the
 * whole chat width. Hooks the per-line background fill (the lambda inside ChatComponent.extractRenderState).
 */
@Mixin(ChatComponent.class)
public abstract class VoxelbitChatBackgroundMixin {
    @WrapOperation(method = "lambda$extractRenderState$1", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/components/ChatComponent$ChatGraphicsAccess;fill(IIIII)V"))
    private static void bitclient$fitBackground(ChatComponent.ChatGraphicsAccess graphics, int x0, int y0, int x1, int y1, int color, Operation<Void> original, @Local(argsOnly = true) GuiMessage.Line line) {
        int textWidth = Minecraft.getInstance().font.width(line.content());
        GuiMessage.Line l = line;
        if (l.tag() != null && l.tag().icon() != null) textWidth += l.tag().icon().width + 6; // (room for a tag icon)
        original.call(graphics, x0, y0, Math.min(x1, textWidth + 4), y1, color);
    }
}
