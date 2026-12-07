#include "luna.h"
#include "widgets/gfx.hpp"
#include "widgets/window.hpp"
#include "widgets/label.hpp"
#include "widgets/button.hpp"
#include "widgets/textfield.hpp"
#include "widgets/events.hpp"
#include "focus.hpp"
#include "desktop/desktop.hpp"
#include "desktop/wm.hpp"
#include "desktop/taskbar.hpp"
#include "desktop/deskicon.hpp"
#include "apps/app.hpp"
#include "luna_ipc.h"
#include "cxxstub.hpp"

extern "C"
{
#include <input.h>
#include <fb.h>
#include <unistd.h>
#include <rtc.h>
#include <stdio.h>
#include <ipc.h>
}

static constexpr int CURSOR_W = 12;
static constexpr int CURSOR_H = 18;

static int g_mx, g_my, g_omx, g_omy;
static int g_cursor_saved;
static uint32_t g_cursor_under[CURSOR_W * CURSOR_H];
static bool g_running;
static bool *g_running_ptr = nullptr;

static Desktop *g_desk = nullptr;

static long g_luna_port = -1;
static bool g_ipc_dirty = false;

Wm *g_luna_wm = nullptr;

static constexpr int kMaxExt = 8;

struct ExtWin {
    int used;
    int id;
    Window win;
    char title_storage[LUNA_TITLE_MAX];
};

static ExtWin g_ext[kMaxExt];
static int g_next_id = 1;

static int ext_alloc(const char *title, int w, int h)
{
    if (!g_luna_wm || w < 80 || h < 60)
        return -1;

    for (int i = 0; i < kMaxExt; i++) {
        if (g_ext[i].used)
            continue;

        ExtWin *e = &g_ext[i];

        new (&e->win) Window();

        e->used = 1;
        e->id = g_next_id++;

        int n = 0;
        if (title) {
            while (title[n] && n < LUNA_TITLE_MAX - 1) {
                e->title_storage[n] = title[n];
                n++;
            }
        }
        e->title_storage[n] = '\0';

        e->win.x = 80 + (i * 24);
        e->win.y = 60 + (i * 24);
        e->win.w = w;
        e->win.h = h;
        e->win.title = e->title_storage;
        e->win.visible = false;

        if (!g_luna_wm->add(&e->win)) {
            e->win.~Window();
            e->used = 0;
            return -1;
        }
        return e->id;
    }
    return -1;
}

static ExtWin *ext_find(int id)
{
    for (int i = 0; i < kMaxExt; i++)
        if (g_ext[i].used && g_ext[i].id == id)
            return &g_ext[i];
    return nullptr;
}

static void reply_to(const char *reply_port, int window_id)
{
    if (!reply_port || !reply_port[0])
        return;

    long idx = port_find(reply_port);
    if (idx < 0)
        return;

    luna_reply r;
    r.window_id = window_id;
    port_send(idx, LUNA_MSG_REPLY, &r, sizeof r);
}

static void handle_create(const uint8_t *payload, uint32_t len)
{
    if (len < sizeof(luna_create)) {
        return;
    }

    luna_create c;
    const uint8_t *src = payload;
    uint8_t *dst = (uint8_t *)&c;
    for (uint32_t i = 0; i < sizeof c; i++)
        dst[i] = src[i];

    c.title[LUNA_TITLE_MAX - 1] = '\0';
    c.reply_port[LUNA_RPORT_MAX - 1] = '\0';

    if (c.w < 80) c.w = 80;
    if (c.h < 60) c.h = 60;
    if (c.w > 800) c.w = 800;
    if (c.h > 600) c.h = 600;

    int id = ext_alloc(c.title, c.w, c.h);
    reply_to(c.reply_port, id);
}

static void handle_show(const uint8_t *payload, uint32_t len)
{
    if (len < sizeof(int32_t))
        return;
    int32_t id;
    uint8_t *d = (uint8_t *)&id;
    d[0] = payload[0]; d[1] = payload[1]; d[2] = payload[2]; d[3] = payload[3];

    ExtWin *e = ext_find(id);
    if (!e)
        return;
    e->win.visible = true;
    if (g_luna_wm)
        g_luna_wm->raise(&e->win);
    e->win.mark_dirty();
}

static void handle_close(const uint8_t *payload, uint32_t len)
{
    if (len < sizeof(int32_t))
        return;
    int32_t id;
    uint8_t *d = (uint8_t *)&id;
    d[0] = payload[0]; d[1] = payload[1]; d[2] = payload[2]; d[3] = payload[3];

    ExtWin *e = ext_find(id);
    if (!e)
        return;
    e->win.visible = false;
    e->win.mark_dirty();
}

static void luna_ipc_init(void)
{
    g_luna_port = port_create(LUNA_PORT_NAME);
    if (g_luna_port < 0)
        printf("luna: port_create failed\n");
    else
        printf("luna: ipc port ready\n");
}

static void luna_ipc_poll(void)
{
    if (g_luna_port < 0)
        return;

    ipc_message_user_t msg;
    while (port_try_receive(g_luna_port, &msg) == 0) {
        const uint8_t *payload = msg.inline_data;

        if (msg.data)
            payload = (const uint8_t *)msg.data;

        switch (msg.code) {
        case LUNA_MSG_CREATE:
            handle_create(payload, msg.length);
            break;
        case LUNA_MSG_SHOW:
            handle_show(payload, msg.length);
            break;
        case LUNA_MSG_CLOSE:
            handle_close(payload, msg.length);
            break;
        default:
            break;
        }
    }
}

void luna_set_wallpaper(uint32_t colour)
{
    if (!g_desk)
        return;
    g_desk->wallpaper = colour;
    g_desk->mark_dirty();
}

static void cursor_erase(Gfx &g)
{
    if (!g_cursor_saved)
        return;
    for (int row = 0; row < CURSOR_H; row++)
        for (int col = 0; col < CURSOR_W; col++)
            g.put_pixel(g_omx + col, g_omy + row,
                        g_cursor_under[row * CURSOR_W + col]);
    g_cursor_saved = 0;
}

static void cursor_draw(Gfx &g)
{
    static const char *shape[] = {
        "X          ",
        "XX         ",
        "X.X        ",
        "X..X       ",
        "X...X      ",
        "X....X     ",
        "X.....X    ",
        "X......X   ",
        "X.......X  ",
        "X.....XXXXX",
        "X..X..X    ",
        "X.X X..X   ",
        "XX  X..X   ",
        "     X..X  ",
        "      XX   ",
    };

    int sw = g.width(), sh = g.height();
    if (g_mx < 0)
        g_mx = 0;
    if (g_my < 0)
        g_my = 0;
    if (sw > CURSOR_W && g_mx > sw - CURSOR_W)
        g_mx = sw - CURSOR_W;
    if (sh > CURSOR_H && g_my > sh - CURSOR_H)
        g_my = sh - CURSOR_H;

    for (int row = 0; row < CURSOR_H; row++)
        for (int col = 0; col < CURSOR_W; col++)
            g_cursor_under[row * CURSOR_W + col] =
                g.get_pixel(g_mx + col, g_my + row);
    g_cursor_saved = 1;
    g_omx = g_mx;
    g_omy = g_my;

    for (int r = 0; r < 15; r++)
        for (int c = 0; c < 11; c++)
        {
            char ch = shape[r][c];
            if (ch == ' ')
                continue;
            g.put_pixel(g_mx + c, g_my + r,
                        ch == 'X' ? 0xFFFFFFFFu : 0x000000u);
        }
}

static void action_exit(void *user)
{
    (void)user;
    if (g_running_ptr)
        *g_running_ptr = false;
}

extern "C" void luna_run(void)
{
    Gfx gfx;
    gfx.init_from_fb();
    if (gfx.width() <= 0)
        return;

    mouse_set_bounds(gfx.width(), gfx.height());
    g_mx = gfx.width() / 2;
    g_my = gfx.height() / 2;
    g_running = true;
    g_running_ptr = &g_running;

    Wm wm;
    g_luna_wm = &wm;

    luna_ipc_init();

    Desktop desk;
    desk.x = 0;
    desk.y = 0;
    desk.w = gfx.width();
    desk.h = gfx.height();
    g_desk = &desk;
    desk.wallpaper = Theme::desktop;

    desk.wm = &wm;
    g_luna_wm = &wm;

    Taskbar bar;
    bar.wm = &wm;
    bar.layout(gfx.width(), gfx.height());
    desk.taskbar = &bar;

    StartMenu menu;
    menu.visible = false;
    menu.open = false;
    menu.parent = nullptr;

    luna_apps_register_menu(menu);
    menu.add_item("Exit Luna", "System", action_exit, nullptr);
    bar.menu = &menu;

    // luna_icon_t about_ic{};
    // luna_icon_load("about.rgba", 32, 32, &about_ic);
    
    // DeskIcon icon_about;
    // icon_about.x = 24;
    // icon_about.y = 24;
    // icon_about.w = 72;
    // icon_about.h = 60;
    // icon_about.label = "About";
    // icon_about.rgba = about_ic.rgba;
    // icon_about.iw = about_ic.w;
    // icon_about.ih = about_ic.h;
    // icon_about.on_open = app_about_open;
    // icon_about.user = nullptr;

    // desk.add(&icon_about);

    auto composite = [&]()
    {
        g_cursor_saved = 0;
        desk.paint_tree(gfx);
        wm.paint_all(gfx);
        bar.paint_tree(gfx);
        if (menu.open && menu.visible)
            menu.paint_tree(gfx);
        cursor_draw(gfx);
        gfx.present();
    };

    composite();

    uint8_t prev_buttons = 0;
    Window *drag_win = nullptr;

    static int last_min = -1;

    while (g_running)
    {
        bool full = false;

        luna_ipc_poll();
        if (g_ipc_dirty) {
            g_ipc_dirty = false;
            full = true;
        }

        rtc_time_t t;
        rtc_read(&t);
        if ((int)t.minute != last_min)
        {
            last_min = t.minute;
            bar.mark_dirty();
        }

        mouse_state st;
        bool got_mouse = (mouse_get_state(&st) == 0);
        if (!got_mouse) {
            /* no mouse event this pass */
        }

        Event ev{};
        ev.x = st.x;
        ev.y = st.y;
        ev.buttons = st.buttons;

        if (st.buttons != prev_buttons)
        {
            if ((st.buttons & 1) && !(prev_buttons & 1))
                ev.type = EventType::MouseDown;
            else if (!(st.buttons & 1) && (prev_buttons & 1))
                ev.type = EventType::MouseUp;
            else
                ev.type = EventType::MouseMove;
            prev_buttons = st.buttons;
            full = true;
        }
        else
        {
            ev.type = EventType::MouseMove;
        }

        if (drag_win && (st.buttons & 1) &&
            (ev.type == EventType::MouseMove || ev.type == EventType::MouseUp))
        {
            drag_win->on_event(ev);
            if (ev.type == EventType::MouseUp)
                drag_win = nullptr;
        }
        else if (menu.open && menu.visible &&
                 menu.contains_screen(ev.x, ev.y))
        {
            menu.on_event(ev);
            full = true;
        }
        else if (bar.contains_screen(ev.x, ev.y))
        {
            bar.on_event(ev);
            full = true;
        }
        else if (Window *hit = wm.hit(ev.x, ev.y))
        {
            if (menu.open)
                menu.close_menu();
            if (ev.type == EventType::MouseDown)
            {
                wm.raise(hit);
                drag_win = hit;
            }
            hit->on_event(ev);
            if (ev.type == EventType::MouseUp)
                drag_win = nullptr;
        }
        else
        {
            if (menu.open && ev.type == EventType::MouseDown)
                menu.close_menu();
            desk.on_event(ev);
            if (ev.type == EventType::MouseDown)
            {
                drag_win = nullptr;
                full = true;
            }
        }

        if (desk.dirty || bar.dirty || menu.dirty)
            full = true;
        for (int i = 0; i < wm.count; i++)
            if (wm.stack[i] && wm.stack[i]->dirty)
                full = true;

        if (app_explorer_is_open())
            app_explorer_click(ev.x, ev.y);

        bool moved = (st.x != g_mx || st.y != g_my);
        
        bool need = full || desk.dirty || bar.dirty || menu.dirty || (drag_win != nullptr);
        for (int i = 0; i < wm.count; i++)
            if (wm.stack[i] && wm.stack[i]->dirty)
                need = true;

        if (got_mouse && (need || moved)) {
            desk.dirty = bar.dirty = menu.dirty = false;
            for (int i = 0; i < wm.count; i++)
                if (wm.stack[i])
                    wm.stack[i]->dirty = false;

            g_mx = st.x;
            g_my = st.y;

            if (need) {
                composite();
            } else {
                cursor_erase(gfx);
                cursor_draw(gfx);
                gfx.present();
            }
        }

        if (kbd_haschar())
        {
            char c = (char)kbd_getchar();

            if (c == 27)
            {
                if (Focus::current())
                {
                    Focus::clear();
                    composite();
                }
                else
                {
                    g_running = false;
                }
                continue;
            }

            /* if (app_terminal_is_open())
            {
                app_terminal_handle_key(c);
                continue;
            } */

            Event kev{};
            kev.type = EventType::KeyDown;
            kev.key = c;
            kev.x = g_mx;
            kev.y = g_my;
            if (Widget *f = Focus::current())
            {
                f->on_event(kev);
                composite();
            }
        }
    }

    g_luna_wm = nullptr;
    g_running_ptr = nullptr;
    fb_clear(0x0D0D0D);
    write(1, "luna: exited\n", 13);
}

extern "C" int main(void)
{
    luna_run();
    return 0;
}
