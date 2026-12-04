/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import com.llamalad7.mixinextras.injector.v2.WrapWithCondition;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.multiplayer.ServerSelectionList;
import net.minecraft.resources.Identifier;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

/**
 * BitClient, as VoxelbitWorldEntryMixin for the server list: no grey shade over a hovered server's icon, no play arrow
 * (the move up / down arrows stay -- they reorder the list).
 */
@Mixin(ServerSelectionList.OnlineServerEntry.class)
public abstract class VoxelbitServerEntryMixin {
    @WrapWithCondition(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;fill(IIIII)V"))
    private boolean bitclient$noGreyBox(GuiGraphicsExtractor graphics, int x0, int y0, int x1, int y1, int color) {
        return color != -1601138544; // (only the hover shade -- vanilla's 0xA0909090)
    }

    @WrapWithCondition(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;blitSprite(Lcom/mojang/renderpearl/api/pipeline/RenderPipeline;Lnet/minecraft/resources/Identifier;IIII)V"))
    private boolean bitclient$noPlayArrow(GuiGraphicsExtractor graphics, RenderPipeline pipeline, Identifier sprite, int x, int y, int w, int h) {
        String path = sprite.getPath();
        return !(path.endsWith("/join") || path.endsWith("/join_highlighted"));
    }

    // The MOTD keeps whatever font the server sends (user 2026-12-02: "leave the text for the multiplayer motd whatever the
    // font is"): the modern-text switch pauses from the MOTD's line split until the icon after its two lines.
    @org.spongepowered.asm.mixin.injection.Inject(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/Font;split(Lnet/minecraft/network/chat/FormattedText;I)Ljava/util/List;"))
    private void bitclient$motdIn(GuiGraphicsExtractor graphics, int mouseX, int mouseY, boolean hovered, float a, org.spongepowered.asm.mixin.injection.callback.CallbackInfo ci) {
        meteordevelopment.meteorclient.utils.render.VoxelbitText.pause(true);
    }

    @org.spongepowered.asm.mixin.injection.Inject(method = "extractContent", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/screens/multiplayer/ServerSelectionList$OnlineServerEntry;extractIcon(Lnet/minecraft/client/gui/GuiGraphicsExtractor;IILnet/minecraft/resources/Identifier;)V"))
    private void bitclient$motdOut(GuiGraphicsExtractor graphics, int mouseX, int mouseY, boolean hovered, float a, org.spongepowered.asm.mixin.injection.callback.CallbackInfo ci) {
        meteordevelopment.meteorclient.utils.render.VoxelbitText.pause(false);
    }

    @org.spongepowered.asm.mixin.injection.Inject(method = "extractContent", at = @At("RETURN"))
    private void bitclient$motdSafe(GuiGraphicsExtractor graphics, int mouseX, int mouseY, boolean hovered, float a, org.spongepowered.asm.mixin.injection.callback.CallbackInfo ci) {
        meteordevelopment.meteorclient.utils.render.VoxelbitText.pause(false);
    }
}
