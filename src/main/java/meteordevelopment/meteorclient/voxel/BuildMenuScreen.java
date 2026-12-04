/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.voxel;

import meteordevelopment.meteorclient.gui.GuiTheme;
import meteordevelopment.meteorclient.gui.WidgetScreen;
import meteordevelopment.meteorclient.gui.widgets.containers.WTable;
import meteordevelopment.meteorclient.gui.widgets.containers.WWindow;
import meteordevelopment.meteorclient.gui.widgets.pressable.WButton;

import java.util.List;

/**
 * BitClient: the BUILDS menu on B (user 2026-12-03: "when I press b, open up a menu that displays all the builds, for
 * example the cobblestone s should appear along with the new chicken cooker") -- one row per schematic in schematics/
 * (BuildPlacer.list), its size and block count beside it. Picking one closes the menu and shows it as a hologram
 * where you look (BuildPlacer.select). B again (or Esc) closes it. Opens in the middle of the screen.
 */
public class BuildMenuScreen extends WidgetScreen {
    public BuildMenuScreen(GuiTheme theme) {
        super(theme, "Builds");
    }

    @Override
    public void initWidgets() {
        WWindow window = add(theme.window("BUILDS")).center().widget();
        // No card behind the rows -- just the title pill and the build pills (user 2026-12-03: "remove the box around
        // the kfc pill"), as the module category windows do.
        if (window instanceof meteordevelopment.meteorclient.gui.themes.meteor.widgets.WMeteorWindow mw) mw.pillsOnly = true;
        List<BuildPlacer.Build> builds = BuildPlacer.list();
        if (builds.isEmpty()) {
            window.add(theme.label("no builds in schematics/ yet")).expandX();
            return;
        }

        WTable table = window.add(theme.table()).expandX().widget();
        String current = BuildPlacer.activeName();
        // The window keeps the width it had with the "7x4x9 · 111" column beside each name (user 2026-12-03: "remove
        // these numbers ... keep the width, make the kfc box wider and make it pill shaped"): each build is ONE pill
        // as wide as name + that column used to be.
        double keep = 0;
        for (BuildPlacer.Build b : builds) {
            String old = b.sx() + "x" + b.sy() + "x" + b.sz() + "  ·  " + b.blocks();
            keep = Math.max(keep, theme.textWidth(b.name()) + theme.pad() * 2 + theme.scale(3) + theme.textWidth(old));
        }
        for (BuildPlacer.Build b : builds) {
            String label = b.name().equals(current) ? "> " + b.name() : b.name();
            WButton pick = table.add(theme.button(label)).minWidth(keep * 1.25).expandX().widget();
            pick.pill = true;
            pick.grow = 1.25; // (25% larger, width and height -- user 12-03)
            if (window instanceof meteordevelopment.meteorclient.gui.themes.meteor.widgets.WMeteorWindow mw && mw.matchPill == null) mw.matchPill = pick;
            pick.action = () -> {
                BuildPlacer.select(b);
                onClose();
            };
            table.row();
        }

        if (current != null) {
            WButton away = window.add(theme.button("put the hologram away")).expandX().widget();
            away.action = () -> {
                BuildPlacer.cancel();
                onClose();
            };
        }
        // (no help line: it set the window's width -- user 2026-12-03: "make this ui much thinner on the sides ...
        // remove the text at the bottom"; the controls are in the chat line on picking a build)
    }
}
