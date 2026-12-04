/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.mixin;

import meteordevelopment.meteorclient.utils.render.MangoBackground;
import meteordevelopment.meteorclient.utils.render.VoxelbitTitleScreen;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.gui.components.LogoRenderer;
import net.minecraft.client.gui.components.PlainTextButton;
import net.minecraft.client.gui.components.SplashRenderer;
import net.minecraft.client.gui.components.SpriteIconButton;
import net.minecraft.client.gui.components.events.GuiEventListener;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.client.gui.screens.TitleScreen;
import net.minecraft.network.chat.Component;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.Redirect;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.util.List;

/**
 * BitClient's title screen (drawn by VoxelbitTitleScreen). Meteor's credits line top-right is gone (user 2026-12-02:
 * "remove the bitclient by minegame... text from the top right"), so is its click handler.
 */
@Mixin(TitleScreen.class)
public abstract class TitleScreenMixin extends Screen {
    public TitleScreenMixin(Component title) {
        super(title);
    }

    /**
     * Layout (user 2026-12-02): no Realms pill ("remove minecraft realms pill"); the text pills one centred column as wide
     * as the widest label needs ("shorter on the sides to fit the text") -- SINGLEPLAYER, MULTIPLAYER, OPTIONS, QUIT GAME
     * (Options + Quit no longer fit side by side at that width), the block centred under the wordmark. The friends,
     * language and accessibility buttons are gone too ("remove the friends button, language button, and accessibility
     * settings from the bottom"). Geometry: VoxelbitTitleScreen.layout (25% smaller pills since 12-02).
     */
    @Inject(method = "init", at = @At("TAIL"))
    private void bitclient$layout(CallbackInfo ci) {
        for (GuiEventListener child : List.copyOf(this.children())) {
            if (child instanceof SpriteIconButton icon) this.removeWidget(icon);
            else if (child instanceof Button b && !(b instanceof PlainTextButton) && "menu.online".equals(VoxelbitTitleScreen.key(b))) this.removeWidget(b);
        }
        VoxelbitTitleScreen.layout((TitleScreen) (Object) this);
    }

    /** No Realms news / invites badge either (it sat on the Realms button). */
    @Inject(method = "realmsNotificationsEnabled", at = @At("HEAD"), cancellable = true)
    private void bitclient$noRealmsBadge(CallbackInfoReturnable<Boolean> cir) {
        cir.setReturnValue(false);
    }

    /**
     * The background: the mango in the white room (MangoBackground; user 2026-12-03 -- was the title video, TitleVideo),
     * else the vanilla panorama. Over the video, a soft dark scrim at the top and bottom so the white wordmark and footer read on
     * snow and sky.
     */
    @Redirect(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/screens/TitleScreen;extractPanorama(Lnet/minecraft/client/gui/GuiGraphicsExtractor;F)V"))
    private void bitclient$background(TitleScreen self, GuiGraphicsExtractor graphics, float a) {
        if (!MangoBackground.available()) {
            this.extractPanorama(graphics, a);
            return;
        }
        MangoBackground.draw(graphics);
        int w = graphics.guiWidth(), h = graphics.guiHeight();
        graphics.fillGradient(0, 0, w, h * 45 / 100, 0x73000000, 0x00000000);
        graphics.fillGradient(0, h * 75 / 100, w, h, 0x00000000, 0x66000000);
    }

    // The Minecraft logo, the splash and the version line give way to VoxelbitTitleScreen's wordmark + footer.
    @Redirect(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/components/LogoRenderer;extractRenderState(Lnet/minecraft/client/gui/GuiGraphicsExtractor;IF)V"))
    private void bitclient$noLogo(LogoRenderer logo, GuiGraphicsExtractor graphics, int width, float alpha) {}

    @Redirect(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/components/SplashRenderer;extractRenderState(Lnet/minecraft/client/gui/GuiGraphicsExtractor;ILnet/minecraft/client/gui/Font;F)V"))
    private void bitclient$noSplash(SplashRenderer splash, GuiGraphicsExtractor graphics, int width, Font font, float alpha) {}

    @Redirect(method = "extractRenderState", at = @At(value = "INVOKE", target = "Lnet/minecraft/client/gui/GuiGraphicsExtractor;text(Lnet/minecraft/client/gui/Font;Ljava/lang/String;III)V"))
    private void bitclient$noVersion(GuiGraphicsExtractor graphics, Font font, String str, int x, int y, int color) {}
}
