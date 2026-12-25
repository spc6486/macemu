// The GTK2 notebook and GTK3 stack share the same controls and save policy.
#ifndef BOOKMAC_GTK_H
#define BOOKMAC_GTK_H
#include "bookmac_prefs.h"
#include <initializer_list>

namespace bookmac_ui {
#define BM_WIDGET(key, value, caption) static GtkWidget *key;
BOOKMAC_OPTIONS(BM_WIDGET)
#undef BM_WIDGET

static bool active(GtkWidget *w)
{
    return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
}

static void sensitivity(GtkToggleButton *, gpointer)
{
    const bool jit = active(bmjit);
    const bool selective = jit && !active(bmblocks);
    gtk_widget_set_sensitive(bmblocks, jit);
    gtk_widget_set_sensitive(bmtextures, selective);
    gtk_widget_set_sensitive(bmregisters, selective);
    gtk_widget_set_sensitive(bmblit, selective && active(bmvbl));
#ifdef SHEEPSHAVER
    gtk_widget_set_sensitive(bmpresent, selective && active(bmvbl));
#endif
}

static void store()
{
#define BM_SAVE(key, value, caption) PrefsReplaceBool(#key, active(key));
    BOOKMAC_OPTIONS(BM_SAVE)
#undef BM_SAVE
}

static void defaults(GtkButton *, gpointer)
{
#define BM_RESET(key, value, caption) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(key), value);
    BOOKMAC_OPTIONS(BM_RESET)
#undef BM_RESET
}

static GtkWidget *section(GtkWidget *box, const char *title)
{
    GtkWidget *frame = gtk_frame_new(title);
    gtk_box_pack_start(GTK_BOX(box), frame, FALSE, FALSE, 0);
    GtkWidget *column = gtk_vbox_new(FALSE, 1);
    gtk_container_set_border_width(GTK_CONTAINER(column), 6);
    gtk_container_add(GTK_CONTAINER(frame), column);
    return column;
}

static void append(GtkWidget *parent)
{
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
#define BM_ADD(key, value, caption) \
    key = gtk_check_button_new_with_label(caption); \
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(key), PrefsFindBool(#key));
    BOOKMAC_OPTIONS(BM_ADD)
#undef BM_ADD
    auto add = [&](const char *name, std::initializer_list<GtkWidget *> items) {
        GtkWidget *column = section(box, name);
        for (auto *w : items)
            gtk_box_pack_start(GTK_BOX(column), w, FALSE, FALSE, 0);
    };
    add("Processor", {bmjit, bmblocks, bmtextures, bmregisters});
    add("Display", {bmvbl,
#ifdef SHEEPSHAVER
        bmpresent,
#endif
        bmidle});
    add("Efficiency", {bmticks, bmadaptive, bmblit});
    gtk_widget_set_tooltip_text(bmblocks, "Tries more code paths. Can slow games. Test on a copy of your disk.");
    gtk_widget_set_tooltip_text(bmidle, "Skips at most one clean scan on the threaded display path.");
    gtk_widget_set_tooltip_text(bmblit, "Needs selective JIT and synchronized 8-bit video. May slow demanding games.");
    for (GtkWidget *w : {bmjit, bmblocks, bmvbl})
        g_signal_connect(w, "toggled", G_CALLBACK(sensitivity), NULL);
    sensitivity(NULL, NULL);
    GtkWidget *row = gtk_hbox_new(FALSE, 12);
    GtkWidget *reset = gtk_button_new_with_label("Restore defaults");
    g_signal_connect(reset, "clicked", G_CALLBACK(defaults), NULL);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("BookMac 1.0.0   •   Changes apply on Start"), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), reset, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(box);
#if GTK_MAJOR_VERSION >= 3
    gtk_stack_add_titled(GTK_STACK(parent), box, "bookmac", "Performance");
#else
    gtk_notebook_append_page(GTK_NOTEBOOK(parent), box, gtk_label_new("Performance"));
#endif
}
}
#endif
