/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.widgets.pressable;

public abstract class WCheckbox extends WPressable {
    public boolean checked;

    public WCheckbox(boolean checked) {
        this.checked = checked;
    }

    @Override
    protected void onCalculateSize() {
        double pad = pad();
        double s = theme.textHeight();

        width = pad + s + pad;
        height = pad + s + pad;
    }

    @Override
    protected void onPressed(int button) {
        checked = !checked;
    }

    /** BitClient: voxelbit's switch cues -- on: accept, off: close at 0.75. */
    @Override
    protected void pressSound(int button) {
        if (checked) meteordevelopment.meteorclient.utils.render.VoxelbitSounds.play(meteordevelopment.meteorclient.utils.render.VoxelbitSounds.Cue.ACCEPT);
        else meteordevelopment.meteorclient.utils.render.VoxelbitSounds.play(meteordevelopment.meteorclient.utils.render.VoxelbitSounds.Cue.CLOSE, 0.75f);
    }
}
