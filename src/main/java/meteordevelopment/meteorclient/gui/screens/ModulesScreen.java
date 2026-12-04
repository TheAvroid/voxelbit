/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.screens;

import com.mojang.datafixers.util.Pair;
import meteordevelopment.meteorclient.gui.GuiTheme;
import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.tabs.TabScreen;
import meteordevelopment.meteorclient.gui.tabs.Tabs;
import meteordevelopment.meteorclient.gui.utils.Cell;
import meteordevelopment.meteorclient.gui.widgets.containers.WContainer;
import meteordevelopment.meteorclient.gui.widgets.containers.WSection;
import meteordevelopment.meteorclient.gui.widgets.containers.WVerticalList;
import meteordevelopment.meteorclient.gui.widgets.containers.WWindow;
import meteordevelopment.meteorclient.gui.widgets.input.WTextBox;
import meteordevelopment.meteorclient.systems.config.Config;
import meteordevelopment.meteorclient.systems.modules.Category;
import meteordevelopment.meteorclient.systems.modules.Module;
import meteordevelopment.meteorclient.systems.modules.Modules;
import meteordevelopment.meteorclient.utils.misc.NbtUtils;
import meteordevelopment.meteorclient.utils.misc.input.Input;
import meteordevelopment.meteorclient.utils.render.DisplayItemUtils;
import net.minecraft.client.input.KeyEvent;
import net.minecraft.world.item.Items;
import org.apache.commons.lang3.SystemUtils;
import org.jspecify.annotations.NonNull;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

import static com.mojang.blaze3d.platform.InputConstants.*;
import static meteordevelopment.meteorclient.utils.Utils.getWindowHeight;
import static meteordevelopment.meteorclient.utils.Utils.getWindowWidth;

public class ModulesScreen extends TabScreen {
    private WCategoryController controller;
    private WWindow searchWindow;
    private WTextBox searchTextBox;

    public ModulesScreen(GuiTheme theme) {
        super(theme, Tabs.get().getFirst());
    }

    @Override
    public void initWidgets() {
        controller = add(new WCategoryController()).widget();

        // Help
        if (theme.modulesHelpText()) {
            WVerticalList help = add(theme.verticalList()).pad(4).bottom().widget();
            help.add(theme.label("Left click - Toggle module"));
            help.add(theme.label("Right click - Open module settings"));
        }
    }

    @Override
    protected void init() {
        super.init();
        controller.refresh();
    }

    // Category

    protected WWindow createCategory(WContainer c, Category category, List<Module> moduleList) {
        WWindow w = theme.window(category.name);
        w.id = category.name;
        w.padding = 0;
        w.spacing = 0;

        if (theme.categoryIcons()) {
            w.beforeHeaderInit = wContainer -> wContainer.add(theme.item(category.icon.get())).pad(2);
        }

        c.add(w);
        w.view.scrollOnlyWhenMouseOver = true;
        w.view.hasScrollBar = false;
        w.view.spacing = 0;

        for (Module module : moduleList) {
            w.add(theme.module(module)).expandX();
        }

        return w;
    }

    // Active (BitClient): every module that is on, in one window, kept up to date as modules are toggled.

    protected WWindow createActive(WContainer c) {
        WWindow w = theme.window("Active");
        w.id = "active";
        w.padding = 0;
        w.spacing = 0;

        if (theme.categoryIcons()) {
            w.beforeHeaderInit = wContainer -> wContainer.add(theme.item(DisplayItemUtils.toStack(Items.REDSTONE_TORCH))).pad(2);
        }

        c.add(w);
        w.view.scrollOnlyWhenMouseOver = true;
        w.view.hasScrollBar = false;
        w.view.spacing = 0;

        fillActive(w);
        return w;
    }

    /** Names of the active modules, in order -- changes whenever one is turned on or off. */
    protected String activeKey() {
        StringBuilder key = new StringBuilder();
        for (Module module : Modules.get().getAll()) {
            if (module.isActive()) key.append(module.name).append(',');
        }
        return key.toString();
    }

    protected void fillActive(WWindow w) {
        w.clear();

        List<Module> modules = new ArrayList<>();
        for (Module module : Modules.get().getAll()) {
            if (module.isActive()) modules.add(module);
        }
        modules.sort((o1, o2) -> String.CASE_INSENSITIVE_ORDER.compare(o1.title, o2.title));

        for (Module module : modules) {
            var row = w.add(theme.module(module)).expandX().widget();
            // Every row here is on -- drawn like the other panels' rows, not lit with the LED fill.
            if (row instanceof meteordevelopment.meteorclient.gui.themes.meteor.widgets.WMeteorModule m) m.plain = true;
        }
        if (modules.isEmpty()) w.add(theme.label("Nothing on")).expandX().center().pad(6);
    }

    // Search

    protected void createSearchW(WContainer w, String text) {
        if (!text.isEmpty()) {
            // Titles
            List<Pair<Module, String>> modules = Modules.get().searchTitles(text);

            if (!modules.isEmpty()) {
                WSection section = w.add(theme.section("Modules")).expandX().widget();
                section.spacing = 0;

                int count = 0;
                for (Pair<Module, String> p : modules) {
                    if (count >= Config.get().moduleSearchCount.get() || count >= modules.size()) break;
                    section.add(theme.module(p.getFirst(), p.getSecond())).expandX();
                    count++;
                }
            }

            // Settings
            Set<Module> settings = Modules.get().searchSettingTitles(text);

            if (!settings.isEmpty()) {
                WSection section = w.add(theme.section("Settings")).expandX().widget();
                section.spacing = 0;

                int count = 0;
                for (Module module : settings) {
                    if (count >= Config.get().moduleSearchCount.get() || count >= settings.size()) break;
                    section.add(theme.module(module)).expandX();
                    count++;
                }
            }
        }
    }

    protected WWindow createSearch(WContainer c) {
        WWindow w = theme.window("Search");
        w.id = "search";
        searchWindow = w;

        if (theme.categoryIcons()) {
            w.beforeHeaderInit = wContainer -> wContainer.add(theme.item(DisplayItemUtils.toStack(Items.COMPASS))).pad(2);
        }

        c.add(w);
        w.view.scrollOnlyWhenMouseOver = true;
        w.view.hasScrollBar = false;
        w.view.maxHeight -= 20;

        WVerticalList l = theme.verticalList();

        WTextBox text = w.add(theme.textBox("")).minWidth(140).expandX().widget();
        text.setFocused(true);
        searchTextBox = text;
        text.action = () -> {
            l.clear();
            createSearchW(l, text.get());
        };

        w.add(l).expandX();
        createSearchW(l, text.get());

        return w;
    }

    @Override
    public boolean keyPressed(@NonNull KeyEvent input) {
        if (locked) return false;

        boolean ctrl = SystemUtils.IS_OS_MAC
            ? Input.modsMatch(input.modifiers(), MOD_SUPER)
            : Input.modsMatch(input.modifiers(), MOD_CONTROL);

        if (ctrl && input.key() == KEY_F) {
            if (searchWindow != null) searchWindow.setExpanded(true);
            if (searchTextBox != null) {
                searchTextBox.setFocused(true);
                searchTextBox.setCursorMax();
            }

            return true;
        }

        return super.keyPressed(input);
    }

    // Favorites

    protected Cell<WWindow> createFavorites(WContainer c) {
        boolean hasFavorites = Modules.get().getAll().stream().anyMatch(module -> module.favorite);
        if (!hasFavorites) return null;

        WWindow w = theme.window("Favorites");
        w.id = "favorites";
        w.padding = 0;
        w.spacing = 0;

        if (theme.categoryIcons()) {
            w.beforeHeaderInit = wContainer -> wContainer.add(theme.item(DisplayItemUtils.toStack(Items.NETHER_STAR))).pad(2);
        }

        Cell<WWindow> cell = c.add(w);
        w.view.scrollOnlyWhenMouseOver = true;
        w.view.hasScrollBar = false;
        w.view.spacing = 0;

        createFavoritesW(w);
        return cell;
    }

    protected boolean createFavoritesW(WWindow w) {
        List<Module> modules = new ArrayList<>();

        for (Module module : Modules.get().getAll()) {
            if (module.favorite) {
                modules.add(module);
            }
        }

        modules.sort((o1, o2) -> String.CASE_INSENSITIVE_ORDER.compare(o1.name, o2.name));

        for (Module module : modules) {
            w.add(theme.module(module)).expandX();
        }

        return !modules.isEmpty();
    }

    @Override
    public boolean toClipboard() {
        return NbtUtils.toClipboard(Modules.get());
    }

    @Override
    public boolean fromClipboard() {
        return NbtUtils.fromClipboard(Modules.get());
    }

    @Override
    public void reload() {
    }

    // Stuff

    protected class WCategoryController extends WContainer {
        public final List<WWindow> windows = new ArrayList<>();
        private Cell<WWindow> favorites;
        private WWindow active;
        private String activeShown = "";

        @Override
        public void init() {
            // BitClient: the ACTIVE window first.
            active = createActive(this);
            windows.add(active);
            activeShown = activeKey();

            List<Module> moduleList = new ArrayList<>();
            for (Category category : Modules.loopCategories()) {
                for (Module module : Modules.get().getGroup(category)) {
                    if (!Config.get().hiddenModules.get().contains(module)) {
                        moduleList.add(module);
                    }
                }

                // Ensure empty categories are not shown
                if (!moduleList.isEmpty()) {
                    windows.add(createCategory(this, category, moduleList));
                    moduleList.clear();
                }
            }

            // BitClient: no window taller than World -- longer lists (Combat, Player, Movement, Render) scroll inside
            // with the mouse wheel over them.
            WWindow world = null;
            for (WWindow w : windows) if ("World".equals(w.id)) world = w;
            if (world != null) {
                double rowH = theme.scale(4) * 2 + theme.textHeight();
                double cap = world.view.cells.size() * rowH;
                for (WWindow w : windows) {
                    if (w != world) w.view.maxHeight = Math.min(w.view.maxHeight, cap);
                }
            }

            windows.add(createSearch(this));

            // BitClient, once: forget dragged window places so every window starts in the default layout -- one row,
            // flush along the top (a marker file keeps later drags).
            java.io.File reset = new java.io.File(meteordevelopment.meteorclient.MeteorClient.FOLDER, ".bitclient-windows-reset-1");
            if (!reset.exists()) {
                for (WWindow w : windows) {
                    if (w.id == null) continue;
                    meteordevelopment.meteorclient.gui.utils.WindowConfig config = theme.getWindowConfig(w.id);
                    config.x = -1;
                    config.y = -1;
                }
                try {
                    reset.createNewFile();
                } catch (java.io.IOException ignored) {
                }
            }

            refresh();
        }

        @Override
        public boolean render(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
            // BitClient: every panel exactly as tall as World's list at most -- measured after layout (a computed row
            // height came out 10 px short), corrected here and laid out again.
            WWindow world = null;
            for (WWindow w : windows) if ("World".equals(w.id)) world = w;
            if (world != null && world.view.height > 0) {
                boolean changed = false;
                for (WWindow w : windows) {
                    if (w == world || "search".equals(w.id)) continue;
                    if (Math.abs(w.view.maxHeight - world.view.height) > 0.5) {
                        w.view.maxHeight = world.view.height;
                        changed = true;
                    }
                }
                if (changed) invalidate();
            }

            // A module turned on or off (here, by a keybind, a command...) -> the Active window is rebuilt.
            if (active != null) {
                String key = activeKey();
                if (!key.equals(activeShown)) {
                    activeShown = key;
                    fillActive(active);
                }
            }
            return super.render(renderer, mouseX, mouseY, delta);
        }

        protected void refresh() {
            if (favorites == null) {
                favorites = createFavorites(this);
                if (favorites != null) windows.add(favorites.widget());
            } else {
                favorites.widget().clear();

                if (!createFavoritesW(favorites.widget())) {
                    remove(favorites);
                    windows.remove(favorites.widget());
                    favorites = null;
                }
            }
        }

        @Override
        protected void onCalculateWidgetPositions() {
            double pad = theme.scale(4);
            double h = theme.scale(40);

            // BitClient: the category windows sit CENTRED on the screen (voxelbit's panels are centred), each row as one
            // block. Windows the player dragged keep their saved place (WWindow reads its WindowConfig).
            double windowWidth = getWindowWidth();
            double windowHeight = getWindowHeight();
            double y = this.y;
            int start = 0;

            // BitClient: every window as wide as the widest (their insides lay out after this, at the new width).
            // (Search is left out of the measure: its results come and go as you type and must not resize the rest.)
            double widest = 0;
            for (Cell<?> cell : cells) {
                if (cell.widget() instanceof WWindow w && "search".equals(w.id)) continue;
                widest = Math.max(widest, cell.widget().width);
            }
            for (Cell<?> cell : cells) cell.widget().width = widest;

            while (start < cells.size()) {
                // Take as many windows as fit across the screen.
                double rowWidth = 0;
                int end = start;
                while (end < cells.size()) {
                    double w = cells.get(end).widget().width;
                    double next = rowWidth + (end > start ? pad : 0) + w;
                    if (end > start && next > windowWidth - pad * 2) break;
                    rowWidth = next;
                    end++;
                }

                double x = this.x + Math.max(pad, (windowWidth - rowWidth) / 2.0);
                for (int i = start; i < end; i++) {
                    Cell<?> cell = cells.get(i);

                    cell.x = x;
                    cell.y = Math.min(y, Math.max(0, windowHeight - h));

                    cell.width = cell.widget().width;
                    cell.height = cell.widget().height;

                    cell.alignWidget();

                    x += cell.width + pad;
                }

                start = end;
                y += h;
            }

        }
    }
}
