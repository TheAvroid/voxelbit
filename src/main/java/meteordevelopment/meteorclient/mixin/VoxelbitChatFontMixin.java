/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.MeteorClient;
import net.minecraft.client.multiplayer.chat.GuiMessage;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.FontDescription;
import net.minecraft.network.chat.FormattedText;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyArg;

/**
 * BitClient: chat in the UI's modern font -- voxelbit's Jost (assets/bitclient/font/jost.json) -- with its real
 * capitalisation (only BitClient's own UI is drawn in caps). Applied where a message is split into lines, so the
 * wrapping is measured in Jost too; parts of a message that name their own font keep it.
 */
@Mixin(GuiMessage.class)
public abstract class VoxelbitChatFontMixin {
    @Unique
    private static final FontDescription JOST = new FontDescription.Resource(MeteorClient.identifier("jost"));

    @ModifyArg(method = "splitLines", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/components/ComponentRenderUtils;wrapComponents(Lnet/minecraft/network/chat/FormattedText;ILnet/minecraft/client/gui/Font;)Ljava/util/List;"), index = 0)
    private FormattedText bitclient$jost(FormattedText text) {
        // + a SOFT shadow (user 2026-12-03: "make the shadows behind the letters softer"): Minecraft's is the text's colour
        // at 1/4 brightness, fully opaque; ours = the title wordmark's shadow tint (30,32,40) at 40% -- parts that set their
        // own shadow keep it
        if (text instanceof Component component) return component.copy().withStyle(style -> style.withFont(JOST).withShadowColor(0x661E2028));
        return text;
    }
}
