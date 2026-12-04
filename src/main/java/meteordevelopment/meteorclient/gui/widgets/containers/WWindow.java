/*
 * This file is part of the Meteor Client distribution (https://github.com/MeteorDevelopment/meteor-client).
 * Copyright (c) Meteor Development.
 */

package meteordevelopment.meteorclient.gui.widgets.containers;

import meteordevelopment.meteorclient.gui.renderer.GuiRenderer;
import meteordevelopment.meteorclient.gui.utils.Cell;
import meteordevelopment.meteorclient.gui.utils.WindowConfig;
import meteordevelopment.meteorclient.gui.widgets.WWidget;
import meteordevelopment.meteorclient.gui.widgets.pressable.WTriangle;
import net.minecraft.client.input.MouseButtonEvent;
import net.minecraft.util.Mth;

import java.util.function.Consumer;

import static com.mojang.blaze3d.platform.InputConstants.MOUSE_BUTTON_RIGHT;
import static meteordevelopment.meteorclient.utils.Utils.getWindowHeight;
import static meteordevelopment.meteorclient.utils.Utils.getWindowWidth;

public abstract class WWindow extends WVerticalList {
    public double padding = 8;
    public Consumer<WContainer> beforeHeaderInit;
    public String id;

    public final WWidget icon;
    protected final String title;

    protected WHeader header;
    public WView view;

    protected boolean dragging;
    protected boolean expanded = true;
    protected boolean dragged;

    protected double animProgress = 1;

    protected boolean moved = false;
    protected double movedX, movedY;

    private boolean propagateEventsExpanded;

    // BitClient: windows SNAP while dragged -- the mouse moves a raw position; the window glides (eased) to the nearest
    // alignment within reach: flush beside / under another window, level with its edges, the screen's middle or sides.
    protected double dragRawX, dragRawY, snapTargetX, snapTargetY;
    protected boolean snapping;

    public WWindow(WWidget icon, String title) {
        this.icon = icon;
        this.title = title;
    }

    @Override
    public void init() {
        header = header(icon);
        header.theme = theme;
        super.add(header).expandWidgetX().widget();

        // BitClient: windows without padding (the module panels) still get room above the first row and below the last,
        // so the top pill doesn't crowd the title pill.
        view = super.add(theme.view()).expandX().pad(padding).padVertical(Math.max(padding, 6)).widget();

        // BitClient: windows are always open (no collapse -- a click on the title only drags it).
        expanded = true;
        animProgress = 1;
        if (id != null) theme.getWindowConfig(id).expanded = true;
    }

    protected abstract WHeader header(WWidget icon);

    @Override
    public <T extends WWidget> Cell<T> add(T widget) {
        return view.add(widget);
    }

    @Override
    public void clear() {
        view.clear();
    }

    public void setExpanded(boolean expanded) {
        this.expanded = expanded;

        if (id != null) {
            WindowConfig config = theme.getWindowConfig(id);
            config.expanded = expanded;
        }
    }

    @Override
    protected void onCalculateWidgetPositions() {
        if (id != null) {
            WindowConfig config = theme.getWindowConfig(id);

            if (config.x != -1) {
                x = config.x;

                if (x + width > getWindowWidth()) {
                    x = getWindowWidth() - width;
                }
            }

            if (config.y != -1) {
                y = config.y;

                if (y + height > getWindowHeight()) {
                    y = getWindowHeight() - height;
                }
            }
        }

        super.onCalculateWidgetPositions();

        if (moved) {
            move(movedX - x, movedY - y);
        }
    }

    @Override
    public boolean render(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
        if (!visible) return true;

        if (snapping) {
            double f = 1 - Math.exp(-delta * 24);
            double nx = x + (snapTargetX - x) * f, ny = y + (snapTargetY - y) * f;
            boolean there = Math.abs(snapTargetX - nx) < 0.25 && Math.abs(snapTargetY - ny) < 0.25;
            if (there) {
                nx = snapTargetX;
                ny = snapTargetY;
            }
            move(nx - x, ny - y);

            moved = true;
            movedX = x;
            movedY = y;
            if (id != null) {
                WindowConfig config = theme.getWindowConfig(id);
                config.x = x;
                config.y = y;
            }
            if (there && !dragging) snapping = false;
        }

        boolean scissor = (animProgress != 0 && animProgress != 1) || (expanded && animProgress != 1);
        if (scissor) renderer.scissorStart(x, y, width, (height - header.height) * animProgress + header.height);
        boolean toReturn = super.render(renderer, mouseX, mouseY, delta);
        if (scissor) renderer.scissorEnd();

        return toReturn;
    }

    @Override
    protected void renderWidget(WWidget widget, GuiRenderer renderer, double mouseX, double mouseY, double delta) {
        if (expanded || animProgress > 0 || widget instanceof WHeader) {
            widget.render(renderer, mouseX, mouseY, delta);
        }

        propagateEventsExpanded = expanded;
    }

    @Override
    protected boolean propagateEvents(WWidget widget) {
        return widget instanceof WHeader || propagateEventsExpanded;
    }

    /**
     * The SLOT for a window whose raw (mouse-dragged) top-left is rx, ry. A window is only ever in a slot, never in
     * between: columns = flush beside another window or level with its sides, the screen's middle and sides; rows =
     * level with another window's top or flush under it, the top of the screen. The nearest slot that does not
     * overlap another window wins.
     */
    protected double[] snapPosition(double rx, double ry) {
        double gap = theme.scale(4);
        double sw = getWindowWidth(), sh = getWindowHeight();
        double myH = header.height + (height - header.height) * animProgress; // what is shown of this one

        int n = parent instanceof WContainer container ? container.cells.size() : 0;
        double[] xs = new double[3 + 4 * n], ys = new double[1 + 2 * n];
        double[][] others = new double[n][];
        int nx = 0, ny = 0, no = 0;

        xs[nx++] = (sw - width) / 2;
        xs[nx++] = gap;
        xs[nx++] = sw - width - gap;
        // The top row = the default layout's top line (the window list's own top), so a dragged window lines up flush.
        ys[ny++] = parent != null ? parent.y : gap;

        if (parent instanceof WContainer container) {
            for (Cell<?> cell : container.cells) {
                if (!(cell.widget() instanceof WWindow o) || o == this || !o.visible) continue;
                double oh = o.header.height + (o.height - o.header.height) * o.animProgress; // what is shown of it
                others[no++] = new double[] {o.x, o.y, o.width, oh};
                xs[nx++] = o.x;
                xs[nx++] = o.x + o.width + gap;
                xs[nx++] = o.x - width - gap;
                xs[nx++] = o.x + o.width - width;
                ys[ny++] = o.y;
                ys[ny++] = o.y + oh + gap;
            }
        }

        double bestX = Math.max(0, Math.min(rx, sw - width)), bestY = Math.max(0, Math.min(ry, sh - header.height));
        double bestD = Double.MAX_VALUE;
        for (int i = 0; i < nx; i++) {
            double cx = Math.max(0, Math.min(xs[i], sw - width));
            for (int j = 0; j < ny; j++) {
                double cy = Math.max(0, Math.min(ys[j], sh - header.height));

                boolean overlaps = false;
                for (int k = 0; k < no && !overlaps; k++) {
                    double[] r = others[k];
                    overlaps = cx < r[0] + r[2] - 0.5 && cx + width > r[0] + 0.5 && cy < r[1] + r[3] - 0.5 && cy + myH > r[1] + 0.5;
                }
                if (overlaps) continue;

                double d = (cx - rx) * (cx - rx) + (cy - ry) * (cy - ry);
                if (d < bestD) {
                    bestD = d;
                    bestX = cx;
                    bestY = cy;
                }
            }
        }
        return new double[] {bestX, bestY};
    }

    /** BitClient: put the window at nx, ny and keep it there (saved like a drag). */
    public void placeAt(double nx, double ny) {
        move(nx - x, ny - y);
        moved = true;
        movedX = x;
        movedY = y;
        if (id != null) {
            WindowConfig config = theme.getWindowConfig(id);
            config.x = x;
            config.y = y;
        }
    }

    protected abstract class WHeader extends WContainer {
        private final WWidget icon;
        private WTriangle triangle;
        private WHorizontalList list;

        public WHeader(WWidget icon) {
            this.icon = icon;
        }

        @Override
        public void init() {
            if (icon != null) {
                createList();
                add(icon).centerY();
            }

            if (beforeHeaderInit != null) {
                createList();
                beforeHeaderInit.accept(this);
            }

            add(theme.label(title, true)).expandCellX().center().pad(4);
            // BitClient: no collapse triangle -- clicking the title still opens / closes the window.
        }

        private void createList() {
            list = add(theme.horizontalList()).expandX().widget();
            list.spacing = 0;
        }

        @Override
        public <T extends WWidget> Cell<T> add(T widget) {
            if (list != null) return list.add(widget);
            return super.add(widget);
        }

        @Override
        protected void onCalculateSize() {
            width = 0;
            height = 0;

            for (Cell<?> cell : cells) {
                double w = cell.padLeft() + cell.widget().width + cell.padRight();
                if (cell.widget() instanceof WTriangle) w *= 2;

                width += w;
                height = Math.max(height, cell.padTop() + cell.widget().height + cell.padBottom());
            }
        }

        @Override
        public boolean onMouseClicked(MouseButtonEvent click, boolean doubled) {
            if (mouseOver && !doubled) {
                if (click.button() != MOUSE_BUTTON_RIGHT) { // (BitClient: right click no longer folds it)
                    dragging = true;
                    dragged = false;
                    dragRawX = WWindow.this.x;
                    dragRawY = WWindow.this.y;
                }

                return true;
            }

            return false;
        }

        @Override
        public boolean onMouseReleased(MouseButtonEvent click) {
            if (dragging) {
                dragging = false;

                // (BitClient: a click without a drag no longer folds the window away)
            }

            return false;
        }

        @Override
        public void onMouseMoved(double mouseX, double mouseY, double lastMouseX, double lastMouseY) {
            if (dragging) {
                dragRawX += mouseX - lastMouseX;
                dragRawY += mouseY - lastMouseY;

                double[] snapped = snapPosition(dragRawX, dragRawY);
                snapTargetX = snapped[0];
                snapTargetY = snapped[1];
                snapping = true; // WWindow.render glides it there

                dragged = true;
            }
        }

        @Override
        public boolean render(GuiRenderer renderer, double mouseX, double mouseY, double delta) {
            animProgress += (expanded ? 1 : -1) * delta * 14;
            animProgress = Mth.clamp(animProgress, 0, 1);

            if (triangle != null) triangle.rotation = (1 - animProgress) * -90;

            return super.render(renderer, mouseX, mouseY, delta);
        }
    }
}
