#include "level.hpp"
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#ifdef HAVE_LAYER_SHELL
#include <gtk-layer-shell.h>
#endif
#include <cstring>
#include <vector>

namespace {
Dimming dim;
std::vector<GtkWidget *> shades;
GtkWidget *slider, *pauseButton, *panel;
bool useLayer = false, check = false;
double lastOpacity = -1.0;

void clearWindows() {
    for (auto w : shades)
        gtk_widget_destroy(w);
    shades.clear();
    lastOpacity = -1.0;
}

gboolean draw(GtkWidget *, cairo_t *cr, gpointer) {
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, dim.opacity());
    cairo_paint(cr);
    return TRUE;
}

void apply() {
    gtk_button_set_label(GTK_BUTTON(pauseButton), dim.paused ? "Resume" : "Pause");
    double opacity = dim.opacity();
    if (opacity == lastOpacity)
        return;
    lastOpacity = opacity;
    for (auto w : shades) {
        if (!opacity) {
            gtk_widget_hide(w);
            continue;
        }
        gtk_widget_queue_draw(w);
        gtk_widget_show(w);
    }
}

void rebuild() {
    clearWindows();
    auto display = gdk_display_get_default();
    auto screen = gdk_screen_get_default();
    auto visual = gdk_screen_get_rgba_visual(screen);
    if (!check && (!visual || (!useLayer && !gdk_screen_is_composited(screen)))) {
        gtk_widget_set_sensitive(slider, FALSE);
        gtk_window_set_title(GTK_WINDOW(panel), "Dimmer requires a compositor");
        return;
    }
    gtk_widget_set_sensitive(slider, TRUE);
    gtk_window_set_title(GTK_WINDOW(panel), "Dimmer");
    for (int i = 0; i < gdk_display_get_n_monitors(display); ++i) {
        auto monitor = gdk_display_get_monitor(display, i);
        auto w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        auto window = GTK_WINDOW(w);
        gtk_widget_set_app_paintable(w, TRUE);
        if (visual) gtk_widget_set_visual(w, visual);
        gtk_window_set_accept_focus(window, FALSE);
        gtk_window_set_focus_on_map(window, FALSE);
        gtk_window_set_decorated(window, FALSE);
        gtk_window_set_skip_taskbar_hint(window, TRUE);
        gtk_window_set_skip_pager_hint(window, TRUE);
#ifdef HAVE_LAYER_SHELL
        if (useLayer) {
            gtk_layer_init_for_window(window);
            gtk_layer_set_monitor(window, monitor);
            gtk_layer_set_layer(window, GTK_LAYER_SHELL_LAYER_OVERLAY);
            gtk_layer_set_exclusive_zone(window, -1);
            gtk_layer_set_keyboard_mode(window, GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
            for (int edge = 0; edge < GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER; ++edge)
                gtk_layer_set_anchor(window, GtkLayerShellEdge(edge), TRUE);
        } else
#endif
        {
            GdkRectangle bounds{};
            gdk_monitor_get_geometry(monitor, &bounds);
            gtk_window_move(window, bounds.x, bounds.y);
            gtk_window_set_default_size(window, bounds.width, bounds.height);
            gtk_window_set_keep_above(window, TRUE);
            gtk_window_stick(window);
        }
        g_signal_connect(w, "draw", G_CALLBACK(draw), nullptr);
        auto empty = cairo_region_create();
        gtk_widget_input_shape_combine_region(w, empty);
        cairo_region_destroy(empty);
        gtk_widget_realize(w);
        gdk_window_set_pass_through(gtk_widget_get_window(w), TRUE);
        shades.push_back(w);
    }
    apply();
}
void refresh(GdkScreen *, gpointer) { rebuild(); }
void changed(GtkRange *range, gpointer) {
    dim.set(int(gtk_range_get_value(range)));
    apply();
}
void toggle(GtkButton *, gpointer) { dim.paused = !dim.paused; apply(); }
void reset(GtkButton *, gpointer) { gtk_range_set_value(GTK_RANGE(slider), 0); changed(GTK_RANGE(slider), nullptr); }
void about(GtkButton *, gpointer) {
    gtk_show_about_dialog(GTK_WINDOW(panel), "program-name", "Dimmer Native", "comments",
        "A software shade for all displays. Inspired by Dimmer by Nelson Pires "
        "and Twinkle Tray by Alexander Frangos.", nullptr);
}
void quit(GtkWidget *, gpointer) { gtk_main_quit(); }
}

int main(int argc, char **argv) {
    check = argc == 2 && !std::strcmp(argv[1], "--check");
    gtk_init(&argc, &argv);
    auto display = gdk_display_get_default();
#ifdef HAVE_LAYER_SHELL
    useLayer = gtk_layer_is_supported();
#endif
    if (!useLayer && !GDK_IS_X11_DISPLAY(display)) {
        g_printerr("Use X11 or a Wayland session and build supporting gtk-layer-shell.\n");
        return 2;
    }
    panel = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(panel), 320, -1);
    auto box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    gtk_container_add(GTK_CONTAINER(panel), box);
    auto title = gtk_label_new("Extra dim · All displays");
    gtk_container_add(GTK_CONTAINER(box), title);
    auto titles = gtk_check_button_new_with_label("Slider titles");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(titles), TRUE);
    g_object_bind_property(titles, "active", title, "visible", G_BINDING_SYNC_CREATE);
    slider = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 75, 1);
    gtk_container_add(GTK_CONTAINER(box), slider);
    auto buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(buttons), TRUE);
    pauseButton = gtk_button_new_with_label("Pause");
    auto clear = gtk_button_new_with_label("Clear");
    gtk_container_add(GTK_CONTAINER(buttons), pauseButton);
    gtk_container_add(GTK_CONTAINER(buttons), clear);
    gtk_container_add(GTK_CONTAINER(box), buttons);
    gtk_container_add(GTK_CONTAINER(box), titles);
    atk_object_set_name(gtk_widget_get_accessible(slider), "Extra dim, all displays");
    g_signal_connect(slider, "value-changed", G_CALLBACK(changed), nullptr);
    g_signal_connect(pauseButton, "clicked", G_CALLBACK(toggle), nullptr);
    g_signal_connect(clear, "clicked", G_CALLBACK(reset), nullptr);
    auto info = gtk_button_new_with_label("About Dimmer Native");
    gtk_container_add(GTK_CONTAINER(box), info);
    g_signal_connect(info, "clicked", G_CALLBACK(about), nullptr);
    g_signal_connect(panel, "destroy", G_CALLBACK(quit), nullptr);
    auto screen = gdk_screen_get_default();
    g_signal_connect(screen, "monitors-changed", G_CALLBACK(refresh), nullptr);
    g_signal_connect(screen, "composited-changed", G_CALLBACK(refresh), nullptr);
    rebuild();
    if (check) {
        if (!Dimming::check() || shades.empty()) return 1;
        for (auto w : shades)
            if (!gdk_window_get_pass_through(gtk_widget_get_window(w)) ||
                gtk_window_get_accept_focus(GTK_WINDOW(w))) return 1;
        // Check actual controls without showing a visible test shade.
        if (!gtk_widget_get_visible(title)) return 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(titles), FALSE);
        if (gtk_widget_get_visible(title)) return 1;
        clearWindows();
        gtk_range_set_value(GTK_RANGE(slider), 44);
        if (dim.opacity() != .44) return 1;
        gtk_button_clicked(GTK_BUTTON(pauseButton));
        if (dim.opacity()) return 1;
        gtk_button_clicked(GTK_BUTTON(clear));
        return dim.level || dim.paused;
    }
    gtk_widget_show_all(panel);
    gtk_main();
    clearWindows();
}
