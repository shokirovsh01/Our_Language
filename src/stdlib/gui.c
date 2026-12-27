#include "native.h"
#include <gtk/gtk.h>

typedef struct {
    GtkWidget *window;
    double w, h, x, y, dx, dy, paddle;
    gint64 deadline;
    int score;
    gboolean active;
} Scene;

static gboolean draw(GtkWidget *widget, cairo_t *cr, gpointer user)
{
    (void)widget;
    Scene *s = user;
    cairo_set_source_rgb(cr, .07, .08, .16);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, 1, .5, .42);
    cairo_arc(cr, s->x, s->y, 7, 0, 2*G_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, .45, .82, 1);
    cairo_rectangle(cr, s->paddle, s->h-24, 90, 10);
    cairo_fill(cr);
    return FALSE;
}

static gboolean motion(GtkWidget *widget, GdkEventMotion *event, gpointer user)
{
    (void)widget;
    Scene *s = user;
    s->paddle = CLAMP(event->x-45, 0, s->w-90);
    return TRUE;
}

static gboolean update(gpointer user)
{
    Scene *s = user;
    if (s->deadline && g_get_monotonic_time() >= s->deadline) {
        gtk_widget_destroy(s->window);
        return G_SOURCE_CONTINUE;
    }
    if (!s->active) return G_SOURCE_CONTINUE;
    s->x += s->dx;
    s->y += s->dy;
    if (s->x <= 7 || s->x >= s->w-7) s->dx *= -1;
    if (s->y <= 7) s->dy = 3;
    if (s->y >= s->h-7) {
        gtk_widget_destroy(s->window);
        return G_SOURCE_CONTINUE;
    }
    if (s->dy > 0 && s->y >= s->h-31 && s->y < s->h-28 &&
        s->x+7 >= s->paddle && s->x-7 <= s->paddle+90) {
        s->dy = -3;
        g_autofree char *title = g_strdup_printf("ZYRON Pong | %d", ++s->score);
        gtk_window_set_title(GTK_WINDOW(s->window), title);
    }
    gtk_widget_queue_draw(s->window);
    return G_SOURCE_CONTINUE;
}

static void closed(GtkWidget *widget, gpointer user)
{
    (void)widget;
    (void)user;
    gtk_main_quit();
}

J *zy_gui(const char *name, J *args)
{
    if (IS("zygame.collides")) {
        double rect[2][4];
        for (size_t i = 0; i < 2; i++) {
            for (size_t j = 0; j < 4; j++) {
                J *v = json_array_get(ARG(i), j);
                if (!json_is_number(v)) return NULL;
                rect[i][j] = json_number_value(v);
            }
        }
        return json_boolean(rect[0][0] < rect[1][2] && rect[1][0] < rect[0][2] &&
                            rect[0][1] < rect[1][3] && rect[1][1] < rect[0][3]);
    }
    gboolean game = IS("zygame.play");
    if (game && (INT(0)<100 || INT(0)>8192 || INT(1)<100 || INT(1)>8192)) return NULL;
    if (INT(2)<0 || INT(2)>G_MAXINT32 || !gtk_init_check(NULL, NULL)) return NULL;
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    Scene scene = {.window=window, .active=game, .x=27, .y=27, .dx=3, .dy=3};
    if (INT(2)) scene.deadline = g_get_monotonic_time() + INT(2)*1000;
    gtk_window_set_title(GTK_WINDOW(window), game ? "ZYRON Pong" : STR(0));
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    if (game) {
        scene.w = NUM(0);
        scene.h = NUM(1);
        GtkWidget *area = gtk_drawing_area_new();
        gtk_widget_set_size_request(area, (int)scene.w, (int)scene.h);
        gtk_widget_add_events(area, GDK_POINTER_MOTION_MASK);
        g_signal_connect(area, "draw", G_CALLBACK(draw), &scene);
        g_signal_connect(area, "motion-notify-event", G_CALLBACK(motion), &scene);
        gtk_container_add(GTK_CONTAINER(window), area);
    } else {
        gtk_container_set_border_width(GTK_CONTAINER(window), 32);
        gtk_container_add(GTK_CONTAINER(window), gtk_label_new(STR(1)));
    }
    g_signal_connect(window, "destroy", G_CALLBACK(closed), NULL);
    guint timer = g_timeout_add(16, update, &scene);
    gtk_widget_show_all(window);
    gtk_main();
    g_source_remove(timer);
    return game ? json_integer(scene.score) : json_null();
}
