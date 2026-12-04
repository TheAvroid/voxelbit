/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import meteordevelopment.meteorclient.gui.GuiTheme;
import meteordevelopment.meteorclient.gui.WidgetScreen;
import meteordevelopment.meteorclient.gui.widgets.containers.WTable;
import meteordevelopment.meteorclient.gui.widgets.containers.WWindow;
import meteordevelopment.meteorclient.gui.widgets.input.WDoubleEdit;
import meteordevelopment.meteorclient.gui.widgets.pressable.WButton;
import meteordevelopment.meteorclient.gui.widgets.WLabel;

import java.util.function.DoubleConsumer;
import java.util.function.DoubleSupplier;

import static meteordevelopment.meteorclient.MeteorClient.mc;

/**
 * BitClient: voxelbit's HAND ITEM card (engine ui/app_gui.cpp) for the stone pick, on L (user 2026-12-02: "give me
 * sliders to adjust the positioning of the pickaxe, similar to how voxelbit does it. put it on the l keybind"): right /
 * up / forward (10 cm voxels from the eye), yaw / pitch / roll (radians), size; flip x / y / z; copy pose (the
 * HeldPose literal, onto the clipboard -- "let me copy and paste the position in here"); reset pose (the baked one) back.
 * Live: the pick in your hand moves as you drag. Kept between launches (VoxelHeldPose, bitclient/hand-pose.txt).
 * Opens in the MIDDLE of the screen (user 2026-12-03: "load the l menu from the left of the screen to the middle");
 * drag it aside to see the pick.
 */
public class HandItemScreen extends WidgetScreen {
    private WTable table;
    private WLabel copied;

    public HandItemScreen(GuiTheme theme) {
        super(theme, "Hand item");
        VoxelHeldPose.load();
    }

    @Override
    public void initWidgets() {
        WWindow window = add(theme.window("HAND ITEM")).center().widget();
        window.add(theme.label("stone pick")).expandX();
        table = window.add(theme.table()).expandX().widget();
        fill();

        var buttons = window.add(theme.horizontalList()).expandX().widget();
        WButton fx = buttons.add(theme.button("flip x")).widget();
        WButton fy = buttons.add(theme.button("flip y")).widget();
        WButton fz = buttons.add(theme.button("flip z")).widget();
        fx.action = () -> { VoxelHeldPose.flip(0); refill(); };
        fy.action = () -> { VoxelHeldPose.flip(1); refill(); };
        fz.action = () -> { VoxelHeldPose.flip(2); refill(); };

        var row = window.add(theme.horizontalList()).expandX().widget();
        WButton copy = row.add(theme.button("copy pose")).expandX().widget();
        WButton reset = row.add(theme.button("reset pose")).expandX().widget();
        copied = window.add(theme.label("tune it, then copy")).expandX().widget();
        copy.action = () -> {
            String text = VoxelHeldPose.copyText();
            mc.keyboardHandler.setClipboard(text);
            copied.set("copied: " + text);
            VoxelHeldPose.save();
        };
        reset.action = () -> { VoxelHeldPose.reset(); VoxelHeldPose.save(); refill(); };
    }

    private void refill() {
        table.clear();
        fill();
    }

    private void fill() {
        row("right", -30, 30, () -> VoxelHeldPose.x, v -> VoxelHeldPose.x = v);
        row("up", -30, 30, () -> VoxelHeldPose.y, v -> VoxelHeldPose.y = v);
        row("forward", 1, 40, () -> VoxelHeldPose.z, v -> VoxelHeldPose.z = v);
        row("yaw", -Math.PI, Math.PI, () -> VoxelHeldPose.yaw, v -> VoxelHeldPose.yaw = v);
        row("pitch", -Math.PI, Math.PI, () -> VoxelHeldPose.pitch, v -> VoxelHeldPose.pitch = v);
        row("roll", -Math.PI, Math.PI, () -> VoxelHeldPose.roll, v -> VoxelHeldPose.roll = v);
        row("size", 0.25, 2.0, () -> VoxelHeldPose.scale, v -> VoxelHeldPose.scale = v);
    }

    private void row(String name, double min, double max, DoubleSupplier get, DoubleConsumer set) {
        table.add(theme.label(name));
        WDoubleEdit edit = table.add(theme.doubleEdit(get.getAsDouble(), min, max, min, max, 3, false)).expandX().widget();
        edit.action = () -> set.accept(edit.get());
        table.row();
    }

    @Override
    public void removed() {
        super.removed();
        VoxelHeldPose.save();
    }

    @Override
    public boolean isPauseScreen() {
        return false; // (the world -- and the hand -- keep going while it is tuned)
    }
}
