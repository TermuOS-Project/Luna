#include "app.hpp"
#include "../desktop/wm.hpp"
#include "../widgets/window.hpp"
#include "../widgets/label.hpp"
#include "../widgets/button.hpp"

extern "C" {
#include <unistd.h>
#include <dirent.h>
#include <syscall.h>
}

static constexpr int kRows = 16;
static constexpr int kRowH = 18;
static constexpr int kToolY = 36;
static constexpr int kListY = 68;
static constexpr int kPad = 12;

static Window exp_win;
static Label path_lab;
static Label status_lab;
static Button row_btn[kRows];
static Button btn_up;
static Button btn_refresh;
static Button btn_scrolldown;
static Button btn_scrollup;
static bool exp_ready;
static bool exp_opened_once;

static char exp_path[VFS_PATH_MAX] = "/";
static char row_name[64][VFS_NAME_MAX];
static char row_label[64][VFS_NAME_MAX + 24];
static uint32_t row_type[64];
static int row_count;
static int scroll_off;
static int selected = -1;

static char status_buf[80];
static char path_buf[VFS_PATH_MAX + 16];
static char sel_label[kRows][VFS_NAME_MAX + 28];

static void exp_activate(int index);
static void exp_refresh_rows(void);
static void exp_reload(void *user);

static int str_len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static void str_cpy(char *d, const char *s, int max)
{
    int i = 0;
    while (s[i] && i < max - 1) {
        d[i] = s[i];
        i++;
    }
    d[i] = '\0';
}

static void path_parent(char *path)
{
    int n = str_len(path);
    if (n <= 1) {
        path[0] = '/';
        path[1] = '\0';
        return;
    }
    if (path[n - 1] == '/')
        path[--n] = '\0';
    while (n > 0 && path[n - 1] != '/')
        path[--n] = '\0';
    if (n <= 0) {
        path[0] = '/';
        path[1] = '\0';
    }
}

static void path_join(char *path, const char *name)
{
    int n = str_len(path);
    if (n > 0 && path[n - 1] != '/' && n < VFS_PATH_MAX - 1)
        path[n++] = '/';
    for (int i = 0; name[i] && n < VFS_PATH_MAX - 1; i++)
        path[n++] = name[i];
    path[n] = '\0';
}

static void fmt_size(char *out, int cap, uint64_t n)
{
    char tmp[24];
    int i = 0;
    if (n == 0) {
        if (cap > 1) {
            out[0] = '0';
            out[1] = '\0';
        }
        return;
    }
    while (n && i < 20) {
        tmp[i++] = (char)('0' + (n % 10));
        n /= 10;
    }
    int j = 0;
    while (i > 0 && j + 1 < cap)
        out[j++] = tmp[--i];
    out[j] = '\0';
}

static void make_label(int slot, const char *name, uint32_t type, uint64_t size)
{
    char *d = row_label[slot];
    int n = 0;
    const char *tag = (type == VFS_DIR) ? "[DIR]  " : "[FILE] ";
    for (int i = 0; tag[i] && n < (int)sizeof(row_label[0]) - 1; i++)
        d[n++] = tag[i];
    for (int i = 0; name[i] && n < (int)sizeof(row_label[0]) - 1; i++)
        d[n++] = name[i];
    if (type == VFS_DIR && n < (int)sizeof(row_label[0]) - 1)
        d[n++] = '/';
    if (type != VFS_DIR) {
        char sz[24];
        fmt_size(sz, sizeof sz, size);
        if (n + 3 < (int)sizeof(row_label[0]) - 1) {
            d[n++] = ' ';
            d[n++] = ' ';
            for (int i = 0; sz[i] && n < (int)sizeof(row_label[0]) - 1; i++)
                d[n++] = sz[i];
            const char *b = " B";
            for (int i = 0; b[i] && n < (int)sizeof(row_label[0]) - 1; i++)
                d[n++] = b[i];
        }
    }
    d[n] = '\0';
}

static int add_row(const char *name, uint32_t type, uint64_t size)
{
    if (row_count >= 64)
        return 0;
    str_cpy(row_name[row_count], name, VFS_NAME_MAX);
    row_type[row_count] = type;
    make_label(row_count, name, type, size);
    row_count++;
    return 1;
}

static void rebuild_sel_labels(void)
{
    for (int i = 0; i < kRows; i++) {
        int idx = scroll_off + i;
        if (idx < 0 || idx >= row_count) {
            sel_label[i][0] = '\0';
            continue;
        }
        if (idx == selected) {
            sel_label[i][0] = '>';
            sel_label[i][1] = ' ';
            str_cpy(sel_label[i] + 2, row_label[idx], (int)sizeof(sel_label[i]) - 2);
        } else {
            str_cpy(sel_label[i], row_label[idx], (int)sizeof(sel_label[i]));
        }
    }
}

static void update_status(const char *override_msg)
{
    if (override_msg) {
        str_cpy(status_buf, override_msg, (int)sizeof status_buf);
        status_lab.text = status_buf;
        status_lab.mark_dirty();
        return;
    }

    if (row_count == 0) {
        str_cpy(status_buf, "(empty)", (int)sizeof status_buf);
    } else {
        char num[12];
        fmt_size(num, sizeof num, (uint64_t)row_count);
        int n = 0;
        for (int i = 0; num[i] && n < 60; i++)
            status_buf[n++] = num[i];
        const char *suf = " object(s)";
        for (int i = 0; suf[i] && n < 70; i++)
            status_buf[n++] = suf[i];
        if (selected >= 0 && selected < row_count) {
            status_buf[n++] = ' ';
            status_buf[n++] = '-';
            status_buf[n++] = ' ';
            for (int i = 0; row_name[selected][i] && n < 78; i++)
                status_buf[n++] = row_name[selected][i];
        }
        status_buf[n] = '\0';
    }
    status_lab.text = status_buf;
    status_lab.mark_dirty();
}

static void exp_refresh_rows(void)
{
    rebuild_sel_labels();
    for (int i = 0; i < kRows; i++) {
        int idx = scroll_off + i;
        row_btn[i].text = (idx < row_count) ? sel_label[i] : "";
        row_btn[i].mark_dirty();
    }
    update_status(nullptr);
    exp_win.mark_dirty();
}

static void exp_row_click(void *user)
{
    int slot = (int)(long)user;
    int index = scroll_off + slot;
    if (index < 0 || index >= row_count)
        return;

    if (index == selected) {
        exp_activate(index);
        return;
    }
    selected = index;
    exp_refresh_rows();
}

static void exp_activate(int index)
{
    if (index < 0 || index >= row_count)
        return;

    if (row_type[index] != VFS_DIR) {
        selected = index;
        exp_refresh_rows();
        return;
    }

    if (row_name[index][0] == '.' && row_name[index][1] == '.' &&
        row_name[index][2] == '\0')
        path_parent(exp_path);
    else
        path_join(exp_path, row_name[index]);
    exp_reload(nullptr);
}

static void exp_reload(void *user)
{
    (void)user;
    row_count = 0;
    scroll_off = 0;
    selected = -1;

    if (!(exp_path[0] == '/' && exp_path[1] == '\0'))
        add_row("..", VFS_DIR, 0);

    for (int pass = 0; pass < 2; pass++) {
        int fd = open(exp_path, O_RDONLY);
        if (fd < 0) {
            update_status("Cannot open path");
            for (int i = 0; i < kRows; i++) {
                row_btn[i].text = "";
                row_btn[i].mark_dirty();
            }
            {
                const char *pre = "Address: ";
                int n = 0;
                for (int i = 0; pre[i] && n < (int)sizeof(path_buf) - 1; i++)
                    path_buf[n++] = pre[i];
                for (int i = 0; exp_path[i] && n < (int)sizeof(path_buf) - 1; i++)
                    path_buf[n++] = exp_path[i];
                path_buf[n] = '\0';
            }
            path_lab.text = path_buf;
            path_lab.mark_dirty();
            exp_win.mark_dirty();
            return;
        }

        char name[VFS_NAME_MAX];
        for (uint32_t idx = 0; row_count < 64; idx++) {
            if (readdir_vfs(fd, idx, name) != 0)
                break;
            if (name[0] == '.' &&
                (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
                continue;

            char full[VFS_PATH_MAX];
            str_cpy(full, exp_path, VFS_PATH_MAX);
            path_join(full, name);

            uint32_t type = VFS_FILE;
            uint64_t size = 0;
            struct user_stat st;
            if (stat_path(full, &st) == 0) {
                type = st.type;
                size = st.size;
            }

            if (pass == 0 && type != VFS_DIR)
                continue;
            if (pass == 1 && type == VFS_DIR)
                continue;

            if (!add_row(name, type, size))
                break;
        }
        close(fd);
    }

    {
        const char *pre = "Address: ";
        int n = 0;
        for (int i = 0; pre[i] && n < (int)sizeof(path_buf) - 1; i++)
            path_buf[n++] = pre[i];
        for (int i = 0; exp_path[i] && n < (int)sizeof(path_buf) - 1; i++)
            path_buf[n++] = exp_path[i];
        path_buf[n] = '\0';
    }
    path_lab.text = path_buf;
    path_lab.mark_dirty();
    exp_refresh_rows();
}

static void exp_up(void *user)
{
    (void)user;
    path_parent(exp_path);
    exp_reload(nullptr);
}

static void exp_scroll_up(void *user)
{
    (void)user;
    if (scroll_off > 0) {
        scroll_off--;
        exp_refresh_rows();
    }
}

static void exp_scroll_down(void *user)
{
    (void)user;
    if (scroll_off + kRows < row_count) {
        scroll_off++;
        exp_refresh_rows();
    }
}

void app_explorer_open(void *user)
{
    (void)user;

    if (!exp_ready) {
        exp_win.x = 80;
        exp_win.y = 40;
        exp_win.w = 440;
        exp_win.h = 360;
        exp_win.title = "File Explorer";
        exp_win.visible = false;

        btn_up.x = kPad;
        btn_up.y = kToolY;
        btn_up.w = 56;
        btn_up.h = 24;
        btn_up.text = "Up";
        btn_up.on_click = exp_up;
        exp_win.add(&btn_up);

        btn_refresh.x = kPad + 64;
        btn_refresh.y = kToolY;
        btn_refresh.w = 80;
        btn_refresh.h = 24;
        btn_refresh.text = "Refresh";
        btn_refresh.on_click = exp_reload;
        exp_win.add(&btn_refresh);

        btn_scrollup.x = exp_win.w - kPad - 56;
        btn_scrollup.y = kListY;
        btn_scrollup.w = 24;
        btn_scrollup.h = 24;
        btn_scrollup.text = "^";
        btn_scrollup.on_click = exp_scroll_up;
        exp_win.add(&btn_scrollup);

        btn_scrolldown.x = exp_win.w - kPad - 56;
        btn_scrolldown.y = kListY + 28;
        btn_scrolldown.w = 24;
        btn_scrolldown.h = 24;
        btn_scrolldown.text = "v";
        btn_scrolldown.on_click = exp_scroll_down;
        exp_win.add(&btn_scrolldown);

        path_lab.x = kPad + 152;
        path_lab.y = kToolY + 4;
        path_lab.w = exp_win.w - kPad - 164;
        path_lab.h = 18;
        path_lab.text = "Address: /";
        exp_win.add(&path_lab);

        for (int i = 0; i < kRows; i++) {
            row_btn[i].x = kPad;
            row_btn[i].y = kListY + i * kRowH;
            row_btn[i].w = exp_win.w - kPad * 2 - 40;
            row_btn[i].h = kRowH - 2;
            row_btn[i].text = "";
            row_btn[i].on_click = exp_row_click;
            row_btn[i].user = (void *)(long)i;
            exp_win.add(&row_btn[i]);
        }

        status_lab.x = kPad;
        status_lab.y = exp_win.h - 28;
        status_lab.w = exp_win.w - kPad * 2;
        status_lab.h = 16;
        status_lab.text = "";
        exp_win.add(&status_lab);

        exp_ready = true;
        if (g_luna_wm)
            g_luna_wm->add(&exp_win);
    }

    if (!exp_opened_once) {
        exp_path[0] = '/';
        exp_path[1] = '\0';
        exp_opened_once = true;
    }

    exp_win.visible = true;
    if (g_luna_wm)
        g_luna_wm->raise(&exp_win);
    exp_reload(nullptr);
}

/* No list hit-test — buttons only. Safe if Luna still calls this on move. */
void app_explorer_click(int screen_x, int screen_y)
{
    (void)screen_x;
    (void)screen_y;
}

bool app_explorer_is_open(void)
{
    return exp_ready && exp_win.visible;
}
