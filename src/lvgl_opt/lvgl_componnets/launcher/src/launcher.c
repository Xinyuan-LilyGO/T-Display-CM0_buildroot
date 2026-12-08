/**
 * launcher.c - Phone-style LVGL app launcher (English, LVGL v9)
 *
 * Features:
 *   - Scans .desktop files from system + user directories
 *   - Auto-arranged icon grid, paged horizontally
 *   - Swipe left/right to switch pages (lv_tileview)
 *   - Page indicator dots at bottom
 *   - Tap icon -> launch app (works under Wayland/X11 compositor)
 *   - Real PNG icons with fallback to colored letter circles
 *   - Duplicate removal & alphabetical sorting
 *   - Adaptive layout for multiple screen sizes
 *   - Strict grid alignment, no vertical scroll
 */

#include "launcher.h"
#include "launcher_control.h"
#include <lvgl/lvgl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <dirent.h>
#include <ctype.h>
#include <spawn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>

extern char ** environ;

/********************** Data **********************/
typedef struct {
    char name[64];
    char exec[256];
    char icon[320];     /* LVGL path with A: prefix, or empty */
    pid_t pid;          /* Running child process, or 0 when not running */
    uint32_t launch_tick;
    unsigned launch_feedback : 1;
    unsigned terminating : 1;
    lv_obj_t * cell;
    lv_obj_t * icon_obj;
    lv_obj_t * label_obj;
    lv_obj_t * launch_badge;
} app_info_t;

static app_info_t  * apps = NULL;
static int           app_count    = 0;
static int           app_capacity = 0;
static app_info_t  * active_app   = NULL;
static pthread_mutex_t app_state_lock = PTHREAD_MUTEX_INITIALIZER;

static int           page_count      = 0;
static int           current_page    = 0;
static int           g_rows          = 0;
static int           g_per_page      = 0;
static int           dot_obj_count   = 0;
static lv_obj_t    ** dot_objs       = NULL;
static lv_obj_t    * tileview_obj    = NULL;

#define PAGE_DOT_GAP       30
#define PAGE_DOT_SIZE      10
#define PAGE_DOT_ACTIVE_W  24
#define PAGE_DOT_BOTTOM    18
#define LAUNCH_FEEDBACK_MS 3000
#define APP_TERMINATE_GRACE_MS 2000
#define STARTUP_REFRESH_PERIOD_MS 50
#define STARTUP_REFRESH_DURATION_MS 2000
#define DEFAULT_CONTROL_SOCKET "/run/lvgl-phone-launcher/control.sock"
#define DEFAULT_WALLPAPER_LANDSCAPE_PATH "/usr/share/lvgl-phone-launcher/wallpaper-landscape.png"
#define DEFAULT_WALLPAPER_PORTRAIT_PATH "/usr/share/lvgl-phone-launcher/wallpaper-portrait.png"

static void scroll_end_cb(lv_event_t * e);
static uint32_t startup_refresh_started;
static lv_obj_t * wallpaper_obj;
static char wallpaper_source[512 + 1];

/* The default LVGL image cache is 1 MiB, while a 1232x568 ARGB8888
 * wallpaper needs about 2.8 MiB after PNG decoding. */
#define WALLPAPER_IMAGE_CACHE_SIZE (4U * 1024U * 1024U)

/* Kept out of the public lvgl.h umbrella header in this LVGL version. */
void lv_image_cache_resize(uint32_t new_size, bool evict_now);

/* Runtime layout params (computed from screen size) */
static int g_cols;          /* columns per page */
static int g_cell_w;        /* icon cell width */
static int g_cell_h;        /* icon cell height */
static int g_icon_size;     /* icon display size */
static int g_top_bar_h;     /* top inset below the system panel */
static int g_dots_h;        /* bottom indicator height */

/********************** Helpers **********************/

/* Compute adaptive layout based on screen size */
static void compute_layout(int scr_w, int scr_h)
{
    /* Detect portrait phone (tall screen) -> 3 columns for phone-like look */
    int is_portrait = scr_h > scr_w;

    if(is_portrait) {
        g_cols = 3;  /* phone portrait: 3 columns like iPhone */
    }
    else {
        /* Landscape or tablet */
        if(scr_w < 500)       g_cols = 4;
        else if(scr_w < 800)  g_cols = 5;
        else                  g_cols = 6;
    }

    /* Icon size: roughly 1/2 of column width, clamped */
    g_cell_w = scr_w / g_cols;
    g_icon_size = g_cell_w / 2;
    if(g_icon_size < 48)  g_icon_size = 48;
    if(g_icon_size > 80)  g_icon_size = 80;

    /* Cell height = icon + label + padding */
    g_cell_h = g_icon_size + 36;

    /* Small inset below the system panel */
    g_top_bar_h = 16;

    /* Bottom dots area */
    g_dots_h = 44;
}

static void compute_paging(int scr_w, int scr_h,
                           int * rows, int * per_page, int * pages)
{
    int grid_h = scr_h - g_top_bar_h - g_dots_h;
    int calculated_rows = (scr_h > scr_w) ? 6 : grid_h / g_cell_h;
    if(calculated_rows < 1) calculated_rows = 1;

    int calculated_per_page = g_cols * calculated_rows;
    int calculated_pages = (app_count + calculated_per_page - 1) /
                           calculated_per_page;
    if(calculated_pages < 1) calculated_pages = 1;

    *rows = calculated_rows;
    *per_page = calculated_per_page;
    *pages = calculated_pages;
}

static char * trim(char * s)
{
    while(*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    char * end = s + strlen(s);
    while(end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        *--end = 0;
    return s;
}

static int file_exists(const char * p)
{
    return access(p, R_OK) == 0;
}

typedef struct {
    char name[128];
    char path[320];
} icon_path_cache_t;

static icon_path_cache_t icon_path_cache[64];
static int icon_path_cache_count = 0;

static void read_icon_theme(char * theme, size_t theme_size)
{
    static char cached_theme[64];
    static int initialized = 0;
    if(initialized) {
        snprintf(theme, theme_size, "%s", cached_theme);
        return;
    }

    snprintf(cached_theme, sizeof(cached_theme), "%s", "PiXflat");

    const char * home = getenv("HOME");
    if(home == NULL) goto done;

    char path[512];
    snprintf(path, sizeof(path), "%s/.config/gtk-3.0/settings.ini", home);
    FILE * file = fopen(path, "r");
    if(file == NULL) goto done;

    char line[256];
    while(fgets(line, sizeof(line), file) != NULL) {
        char * key = trim(line);
        if(strncmp(key, "gtk-icon-theme-name", 19) != 0) continue;

        char * value = strchr(key, '=');
        if(value == NULL) continue;
        value = trim(value + 1);
        if(*value != '\0') snprintf(cached_theme, sizeof(cached_theme), "%s", value);
        break;
    }
    fclose(file);

done:
    initialized = 1;
    snprintf(theme, theme_size, "%s", cached_theme);
}

static int use_icon_path(const char * path, char * out, size_t outsz)
{
    if(!file_exists(path)) return 0;
    /* Keep the POSIX path.  LVGL resolves it through the default A drive for
     * filesystem reads, while the PNG decoder opens the source with fopen(). */
    snprintf(out, outsz, "%s", path);
    return 1;
}

/* Strip desktop field codes (%f %F %u %U %i %c %k ...); %% -> % */
static void strip_field_codes(char * exec)
{
    char buf[256];
    size_t j = 0;
    for(size_t i = 0; exec[i] && j < sizeof(buf) - 1; i++) {
        if(exec[i] == '%' && exec[i + 1]) {
            i++;
            if(exec[i] == '%') buf[j++] = '%';
            continue;
        }
        buf[j++] = exec[i];
    }
    buf[j] = 0;
    strcpy(exec, trim(buf));
}

/* Resolve the Icon field to a real file on disk, prefix with A: for LVGL FS */
static void resolve_icon(const char * icon, char * out, size_t outsz)
{
    out[0] = 0;
    if(!icon || !icon[0]) return;

    for(int i = 0; i < icon_path_cache_count; i++) {
        if(strcmp(icon_path_cache[i].name, icon) == 0) {
            snprintf(out, outsz, "%s", icon_path_cache[i].path);
            return;
        }
    }

    if(icon[0] == '/') {                        /* absolute path */
        use_icon_path(icon, out, outsz);
        goto cache_result;
    }

    char path[512];
    const char * extension = strrchr(icon, '.');
    if(extension != NULL) {
        snprintf(path, sizeof(path), "/usr/share/pixmaps/%s", icon);
        if(use_icon_path(path, out, outsz)) goto cache_result;
    }

    char active_theme[64];
    read_icon_theme(active_theme, sizeof(active_theme));
    const char * themes[] = { active_theme, "PiXflat", "hicolor", "Adwaita" };
    const char * sizes[] = { "80x80", "64x64", "48x48", "128x128", "32x32" };
    const char * home = getenv("HOME");

    for(size_t t = 0; t < sizeof(themes) / sizeof(themes[0]); t++) {
        if(t > 0 && strcmp(themes[t], active_theme) == 0) continue;

        for(size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            if(home != NULL) {
                snprintf(path, sizeof(path), "%s/.local/share/icons/%s/%s/apps/%s.png",
                         home, themes[t], sizes[s], icon);
                if(use_icon_path(path, out, outsz)) goto cache_result;
            }

            snprintf(path, sizeof(path), "/usr/share/icons/%s/%s/apps/%s.png",
                     themes[t], sizes[s], icon);
            if(use_icon_path(path, out, outsz)) goto cache_result;
        }

        snprintf(path, sizeof(path), "/usr/share/icons/%s/scalable/apps/%s.svg",
                 themes[t], icon);
        if(use_icon_path(path, out, outsz)) goto cache_result;
    }

    snprintf(path, sizeof(path), "/usr/share/pixmaps/%s%s",
             icon, extension == NULL ? ".png" : "");
    use_icon_path(path, out, outsz);

cache_result:
    if(icon_path_cache_count < (int)(sizeof(icon_path_cache) / sizeof(icon_path_cache[0]))) {
        icon_path_cache_t * cached = &icon_path_cache[icon_path_cache_count++];
        snprintf(cached->name, sizeof(cached->name), "%s", icon);
        snprintf(cached->path, sizeof(cached->path), "%s", out);
    }
}

static int cmp_app(const void * a, const void * b)
{
    return strcasecmp(((const app_info_t *)a)->name, ((const app_info_t *)b)->name);
}

/* Duplicate detection by .desktop basename */
static char seen_ids[200][128];
static int  seen_count = 0;

static int already_seen(const char * id)
{
    for(int i = 0; i < seen_count; i++)
        if(!strcmp(seen_ids[i], id)) return 1;
    return 0;
}

/********************** .desktop parser **********************/

static int program_exists(const char * program)
{
    if(program == NULL || *program == '\0') return 0;
    if(strchr(program, '/') != NULL) return access(program, X_OK) == 0;

    const char * path_env = getenv("PATH");
    if(path_env == NULL) return 0;

    char paths[1024];
    snprintf(paths, sizeof(paths), "%s", path_env);
    char * saveptr = NULL;
    for(char * dir = strtok_r(paths, ":", &saveptr); dir != NULL;
        dir = strtok_r(NULL, ":", &saveptr)) {
        char candidate[512];
        snprintf(candidate, sizeof(candidate), "%s/%s", dir, program);
        if(access(candidate, X_OK) == 0) return 1;
    }
    return 0;
}

static void get_locale_names(char * exact, size_t exact_size,
                             char * language, size_t language_size)
{
    const char * locale = getenv("LC_MESSAGES");
    if(locale == NULL || *locale == '\0') locale = getenv("LANG");
    if(locale == NULL) locale = "";

    snprintf(exact, exact_size, "%s", locale);
    char * suffix = strpbrk(exact, ".@");
    if(suffix != NULL) *suffix = '\0';

    snprintf(language, language_size, "%s", exact);
    char * territory = strchr(language, '_');
    if(territory != NULL) *territory = '\0';
}

static int parse_desktop(const char * path, app_info_t * out)
{
    FILE * f = fopen(path, "r");
    if(!f) return -1;

    char line[512];
    int  in_entry = 0, is_app = 0;
    int  nodisplay = 0, hidden = 0, terminal = 0;
    char name[64] = "", localized_name[64] = "", language_name[64] = "";
    char exec[256] = "", icon[128] = "", try_exec[128] = "";
    char locale[32], language[16], locale_key[48], language_key[32];
    get_locale_names(locale, sizeof(locale), language, sizeof(language));
    snprintf(locale_key, sizeof(locale_key), "Name[%s]", locale);
    snprintf(language_key, sizeof(language_key), "Name[%s]", language);

    while(fgets(line, sizeof(line), f)) {
        char * s = trim(line);
        if(!*s || *s == '#') continue;
        if(*s == '[') { in_entry = (strcmp(s, "[Desktop Entry]") == 0); continue; }
        if(!in_entry) continue;

        char * eq = strchr(s, '=');
        if(!eq) continue;
        *eq = 0;
        char * key = trim(s);
        char * val = trim(eq + 1);

        if(!strcmp(key, "Type"))          is_app    = !strcasecmp(val, "Application");
        else if(!strcmp(key, "Name"))     snprintf(name, sizeof(name), "%s", val);
        else if(locale[0] && !strcmp(key, locale_key))
            snprintf(localized_name, sizeof(localized_name), "%s", val);
        else if(language[0] && !strcmp(key, language_key))
            snprintf(language_name, sizeof(language_name), "%s", val);
        else if(!strcmp(key, "Exec"))     snprintf(exec, sizeof(exec), "%s", val);
        else if(!strcmp(key, "Icon"))     snprintf(icon, sizeof(icon), "%s", val);
        else if(!strcmp(key, "TryExec"))  snprintf(try_exec, sizeof(try_exec), "%s", val);
        else if(!strcmp(key, "NoDisplay")) nodisplay = !strcasecmp(val, "true");
        else if(!strcmp(key, "Hidden"))    hidden    = !strcasecmp(val, "true");
        else if(!strcmp(key, "Terminal"))  terminal  = !strcasecmp(val, "true");
    }
    fclose(f);

    if(!is_app || nodisplay || hidden || terminal) return -1;
    if(!exec[0] || !name[0])                       return -1;
    if(try_exec[0] && !program_exists(try_exec))    return -1;

    memset(out, 0, sizeof(*out));
    const char * display_name = localized_name[0] ? localized_name :
                                (language_name[0] ? language_name : name);
    snprintf(out->name, sizeof(out->name), "%s", display_name);
    snprintf(out->exec, sizeof(out->exec), "%s", exec);
    strip_field_codes(out->exec);
    resolve_icon(icon, out->icon, sizeof(out->icon));
    return 0;
}

static void scan_dir(const char * dir)
{
    DIR * d = opendir(dir);
    if(!d) return;
    struct dirent * de;
    char path[768];

    while((de = readdir(d)) != NULL) {
        if(!strstr(de->d_name, ".desktop")) continue;
        if(already_seen(de->d_name)) continue;

        if(app_count >= app_capacity) {
            int new_capacity = app_capacity ? app_capacity * 2 : 32;
            app_info_t * new_apps = realloc(apps, new_capacity * sizeof(app_info_t));
            if(new_apps == NULL) {
                LV_LOG_ERROR("out of memory while scanning applications");
                break;
            }
            apps = new_apps;
            app_capacity = new_capacity;
        }

        snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        if(parse_desktop(path, &apps[app_count]) == 0) {
            if(seen_count < (int)(sizeof(seen_ids) / sizeof(seen_ids[0]))) {
                snprintf(seen_ids[seen_count], sizeof(seen_ids[0]), "%s", de->d_name);
                seen_count++;
            }
            app_count++;
        }
    }
    closedir(d);
}

static void scan_apps(void)
{
    scan_dir("/usr/share/applications");
    scan_dir("/usr/local/share/applications");

    const char * home = getenv("HOME");
    if(home) {
        char udir[512];
        snprintf(udir, sizeof(udir), "%s/.local/share/applications", home);
        scan_dir(udir);
    }

    qsort(apps, app_count, sizeof(apps[0]), cmp_app);
}

/********************** App launching **********************/

static void set_launch_feedback(app_info_t * app, int enabled)
{
    if(app == NULL || app->cell == NULL || app->launch_badge == NULL) return;

    app->launch_feedback = enabled != 0;
    if(enabled) {
        app->launch_tick = lv_tick_get();
        lv_obj_set_hidden(app->launch_badge, false);
    }
    else {
        lv_obj_set_hidden(app->launch_badge, true);
    }
}

/* app_state_lock must be held while checking or changing process state. */
static int app_is_running_locked(app_info_t * app)
{
    if(app->pid <= 0) return 0;

    int status;
    pid_t result = waitpid(app->pid, &status, WNOHANG);
    if(result == 0) return 1;

    if(result == app->pid) {
        int was_terminating = app->terminating;
        if(WIFEXITED(status) && WEXITSTATUS(status) != 0) {
            fprintf(stderr, "launcher: '%s' exited with status %d\n",
                    app->name, WEXITSTATUS(status));
        }
        else if(WIFSIGNALED(status) && !was_terminating) {
            fprintf(stderr, "launcher: '%s' terminated by signal %d\n",
                    app->name, WTERMSIG(status));
        }
        if(active_app == app) active_app = NULL;
        app->pid = 0;
        app->terminating = 0;
        return 0;
    }

    if(result < 0 && errno == ECHILD) {
        if(active_app == app) active_app = NULL;
        app->pid = 0;
        app->terminating = 0;
        return 0;
    }

    fprintf(stderr, "launcher: could not query '%s' process %ld: %s\n",
            app->name, (long)app->pid, strerror(errno));
    return 1;
}

static int app_is_running(app_info_t * app)
{
    pthread_mutex_lock(&app_state_lock);
    int running = app_is_running_locked(app);
    pthread_mutex_unlock(&app_state_lock);
    return running;
}

static void reap_finished_apps(lv_timer_t * timer)
{
    (void)timer;
    for(int i = 0; i < app_count; i++) {
        int running = app_is_running(&apps[i]);
        /* A kiosk compositor can withhold frame callbacks while the launcher
         * is fully covered. Avoid invalidating its hidden surface, otherwise
         * the Wayland flush wait can stall the launcher event loop. */
        if(!running && apps[i].launch_feedback &&
           lv_tick_elaps(apps[i].launch_tick) >= LAUNCH_FEEDBACK_MS) {
            set_launch_feedback(&apps[i], 0);
        }
    }
}

static void refresh_during_startup(lv_timer_t * timer)
{
    lv_obj_invalidate(lv_screen_active());

    if(lv_tick_elaps(startup_refresh_started) >= STARTUP_REFRESH_DURATION_MS) {
        lv_timer_delete(timer);
    }
}

static void layout_wallpaper(int screen_w, int screen_h)
{
    if(wallpaper_obj == NULL) return;

    const char * wallpaper_path = getenv("LV_PHONE_WALLPAPER");
    if(wallpaper_path == NULL || wallpaper_path[0] == 0) {
        wallpaper_path = screen_h > screen_w ?
                         DEFAULT_WALLPAPER_PORTRAIT_PATH :
                         DEFAULT_WALLPAPER_LANDSCAPE_PATH;
    }

    /* Keep the POSIX path without an explicit "A:" prefix.  LVGL's stdio
     * filesystem resolves the default A drive for header reads, while the
     * LodePNG decoder passes the source directly to fopen(). */
    char next_source[sizeof(wallpaper_source)];
    int written = snprintf(next_source, sizeof(next_source), "%s", wallpaper_path);
    if(written >= 0 && (size_t)written < sizeof(next_source) &&
       strcmp(wallpaper_source, next_source) != 0 && file_exists(wallpaper_path)) {
        snprintf(wallpaper_source, sizeof(wallpaper_source), "%s", next_source);
        lv_image_set_src(wallpaper_obj, wallpaper_source);
    }
    lv_obj_set_size(wallpaper_obj, screen_w, screen_h);
    lv_obj_set_pos(wallpaper_obj, 0, 0);
}

static void create_wallpaper(int screen_w, int screen_h)
{
    const char * wallpaper_path = getenv("LV_PHONE_WALLPAPER");
    if(wallpaper_path == NULL || wallpaper_path[0] == 0) {
        wallpaper_path = screen_h > screen_w ?
                         DEFAULT_WALLPAPER_PORTRAIT_PATH :
                         DEFAULT_WALLPAPER_LANDSCAPE_PATH;
    }

    if(!file_exists(wallpaper_path)) {
        LV_LOG_USER("launcher: wallpaper not found: %s", wallpaper_path);
        return;
    }

    /* See layout_wallpaper(): the decoder needs a POSIX path here. */
    int written = snprintf(wallpaper_source, sizeof(wallpaper_source), "%s", wallpaper_path);
    if(written < 0 || (size_t)written >= sizeof(wallpaper_source)) {
        LV_LOG_WARN("launcher: wallpaper path is too long: %s", wallpaper_path);
        return;
    }

    lv_image_cache_resize(WALLPAPER_IMAGE_CACHE_SIZE, false);
    wallpaper_obj = lv_image_create(lv_screen_active());
    lv_image_set_src(wallpaper_obj, wallpaper_source);
    lv_image_set_inner_align(wallpaper_obj, LV_IMAGE_ALIGN_COVER);
    lv_obj_set_size(wallpaper_obj, screen_w, screen_h);
    lv_obj_set_pos(wallpaper_obj, 0, 0);
    lv_obj_set_clickable(wallpaper_obj, false);
    lv_obj_set_scrollable(wallpaper_obj, false);
    lv_obj_move_to_index(wallpaper_obj, 0);
    LV_LOG_USER("launcher: wallpaper %s", wallpaper_path);
}

static int spawn_app(app_info_t * app, pid_t * pid)
{
    const char * wayland_display = getenv("WAYLAND_DISPLAY");
    const char * x11_display = getenv("DISPLAY");
    const char * runtime_dir = getenv("XDG_RUNTIME_DIR");
    const char * qt_platform = getenv("QT_QPA_PLATFORM");

    /* Qt otherwise prefers xcb on some Raspberry Pi OS installations even
     * when the launcher is running in a Wayland-only session. */
    if(((wayland_display != NULL && wayland_display[0] != '\0') ||
        (runtime_dir != NULL && runtime_dir[0] != '\0')) &&
       (x11_display == NULL || x11_display[0] == '\0') &&
       (qt_platform == NULL || qt_platform[0] == '\0' || strcmp(qt_platform, "xcb") == 0)) {
        if(setenv("QT_QPA_PLATFORM", "wayland", 1) != 0) {
            LV_LOG_WARN("could not select the Qt Wayland platform: %s", strerror(errno));
        }
    }

    char command[sizeof(app->exec) + 6];
    snprintf(command, sizeof(command), "exec %s", app->exec);
    char * const argv[] = { "sh", "-c", command, NULL };

    posix_spawnattr_t attributes;
    int result = posix_spawnattr_init(&attributes);
    if(result != 0) return result;

    result = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    if(result == 0) result = posix_spawnattr_setpgroup(&attributes, 0);
    if(result == 0) {
        result = posix_spawnp(pid, "sh", NULL, &attributes, argv, environ);
    }
    posix_spawnattr_destroy(&attributes);
    return result;
}

static int signal_process_group(pid_t pid, int signal_number)
{
    if(kill(-pid, signal_number) == 0) return 0;
    if(errno == ESRCH && kill(pid, signal_number) == 0) return 0;
    return -1;
}

static void request_home(launcher_control_command_t command, void * user_data)
{
    (void)user_data;
    if(command != LAUNCHER_CONTROL_HOME) return;

    pthread_mutex_lock(&app_state_lock);
    app_info_t * app = active_app;
    if(app == NULL || !app_is_running_locked(app)) {
        pthread_mutex_unlock(&app_state_lock);
        fprintf(stderr, "launcher: home: launcher is already visible\n");
        return;
    }

    if(app->terminating) {
        pthread_mutex_unlock(&app_state_lock);
        return;
    }

    pid_t pid = app->pid;
    app->terminating = 1;
    fprintf(stderr, "launcher: home: closing %s\n", app->name);
    if(signal_process_group(pid, SIGTERM) != 0) {
        if(errno != ESRCH) {
            fprintf(stderr, "launcher: could not close '%s': %s\n",
                    app->name, strerror(errno));
        }
        app->terminating = 0;
        pthread_mutex_unlock(&app_state_lock);
        return;
    }
    pthread_mutex_unlock(&app_state_lock);

    const int poll_interval_us = 50000;
    const int attempts = (APP_TERMINATE_GRACE_MS * 1000) / poll_interval_us;
    for(int i = 0; i < attempts; i++) {
        usleep(poll_interval_us);
        pthread_mutex_lock(&app_state_lock);
        if(active_app != app || app->pid != pid || !app_is_running_locked(app)) {
            pthread_mutex_unlock(&app_state_lock);
            return;
        }
        pthread_mutex_unlock(&app_state_lock);
    }

    pthread_mutex_lock(&app_state_lock);
    if(active_app == app && app->pid == pid && app_is_running_locked(app)) {
        fprintf(stderr, "launcher: forcing '%s' to exit after timeout\n", app->name);
        if(signal_process_group(pid, SIGKILL) != 0 && errno != ESRCH) {
            fprintf(stderr, "launcher: could not kill '%s': %s\n",
                    app->name, strerror(errno));
            app->terminating = 0;
        }
    }
    pthread_mutex_unlock(&app_state_lock);
}

static void cell_clicked(lv_event_t * e)
{
    app_info_t * app = (app_info_t *)lv_event_get_user_data(e);
    if(!app || !app->exec[0]) return;

    if(app->launch_feedback || app_is_running(app)) {
        LV_LOG_USER("already running: %s", app->name);
        return;
    }

    LV_LOG_USER("launch: %s", app->exec);
    pid_t pid;
    int result = spawn_app(app, &pid);
    if(result != 0) {
        LV_LOG_ERROR("failed to launch '%s': %s", app->exec, strerror(result));
        return;
    }

    pthread_mutex_lock(&app_state_lock);
    app->pid = pid;
    app->terminating = 0;
    active_app = app;
    pthread_mutex_unlock(&app_state_lock);
    set_launch_feedback(app, 1);
}

/********************** UI **********************/

static uint32_t name_to_color(const char * name)
{
    static const uint32_t palette[] = {
        0xE74C3C, 0xE67E22, 0xF1C40F, 0x2ECC71,
        0x1ABC9C, 0x3498DB, 0x9B59B6, 0xE91E63,
        0xFF5722, 0x795548, 0x607D8B, 0x3F51B5
    };
    unsigned int h = 0;
    for(int i = 0; name[i]; i++) h = h * 31 + (unsigned char)name[i];
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

/* Create one icon cell at absolute position (x,y) within parent tile */
static void create_cell_at(lv_obj_t * parent, app_info_t * app, int x, int y)
{
    lv_obj_t * cell = lv_button_create(parent);
    app->cell = cell;
    lv_obj_set_size(cell, g_cell_w - 8, g_cell_h - 8);
    lv_obj_set_pos(cell, x, y);
    lv_obj_set_style_bg_opa(cell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(cell, 0, 0);
    lv_obj_set_style_border_width(cell, 0, 0);
    lv_obj_set_style_pad_all(cell, 0, 0);
    lv_obj_set_scrollable(cell, false);

    /* Icon area (centered horizontally, near top) */
    int icon_y = 4;

    if(app->icon[0]) {
        lv_obj_t * img = lv_image_create(cell);
        app->icon_obj = img;
        lv_obj_set_clickable(img, false);
        lv_image_set_src(img, app->icon);
        lv_obj_set_size(img, g_icon_size, g_icon_size);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_align(img, LV_ALIGN_TOP_MID, 0, icon_y);
    }
    else {
        lv_obj_t * circle = lv_obj_create(cell);
        app->icon_obj = circle;
        lv_obj_set_size(circle, g_icon_size, g_icon_size);
        lv_obj_align(circle, LV_ALIGN_TOP_MID, 0, icon_y);
        lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(circle, lv_color_hex(name_to_color(app->name)), 0);
        lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(circle, 0, 0);
        lv_obj_set_style_pad_all(circle, 0, 0);
        lv_obj_set_scrollable(circle, false);
        lv_obj_set_clickable(circle, false);

        lv_obj_t * letter = lv_label_create(circle);
        unsigned char first = (unsigned char)app->name[0];
        char t[2] = { first < 0x80 ? (char)toupper(first) : '?', 0 };
        lv_label_set_text(letter, t);
        lv_obj_set_style_text_font(letter, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(letter, lv_color_white(), 0);
        lv_obj_center(letter);
    }

    /* App name label (below icon) */
    lv_obj_t * lbl = lv_label_create(cell);
    app->label_obj = lbl;
    lv_label_set_text(lbl, app->name);
#if LV_FONT_SOURCE_HAN_SANS_SC_14_CJK
    lv_obj_set_style_text_font(lbl, &lv_font_source_han_sans_sc_14_cjk, 0);
#else
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
#endif
    lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(lbl, false);
    lv_obj_set_size(lbl, g_cell_w - 16, 18);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -2);

    lv_obj_t * badge = lv_obj_create(cell);
    app->launch_badge = badge;
    lv_obj_set_size(badge, 14, 14);
    lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(0x2ECC71), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(badge, lv_color_white(), 0);
    lv_obj_set_style_border_width(badge, 2, 0);
    lv_obj_set_style_pad_all(badge, 0, 0);
    lv_obj_set_scrollable(badge, false);
    lv_obj_set_clickable(badge, false);
    lv_obj_set_hidden(badge, true);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, g_icon_size / 2 - 8, 0);

    lv_obj_add_event_cb(cell, cell_clicked, LV_EVENT_CLICKED, app);
}

static void destroy_launcher_grid(void)
{
    if(tileview_obj != NULL) {
        lv_obj_delete(tileview_obj);
        tileview_obj = NULL;
    }

    if(dot_objs != NULL) {
        for(int i = 0; i < dot_obj_count; i++) {
            if(dot_objs[i] != NULL) lv_obj_delete(dot_objs[i]);
        }
        free(dot_objs);
        dot_objs = NULL;
    }
    dot_obj_count = 0;

    for(int i = 0; i < app_count; i++) {
        apps[i].cell = NULL;
        apps[i].icon_obj = NULL;
        apps[i].label_obj = NULL;
        apps[i].launch_badge = NULL;
    }
}

static int create_launcher_grid(int screen_w, int screen_h)
{
    int grid_h = screen_h - g_top_bar_h - g_dots_h;
    if(grid_h < 1) grid_h = 1;

    dot_objs = calloc((size_t)page_count, sizeof(*dot_objs));
    if(dot_objs == NULL) {
        LV_LOG_ERROR("out of memory while creating page indicators");
        return -1;
    }
    dot_obj_count = page_count;

    for(int i = 0; i < page_count; i++) {
        lv_obj_t * d = lv_obj_create(lv_screen_active());
        lv_obj_set_size(d, PAGE_DOT_SIZE, PAGE_DOT_SIZE);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_set_style_border_width(d, 0, 0);
        lv_obj_set_style_pad_all(d, 0, 0);
        lv_obj_set_scrollable(d, false);
        lv_obj_set_clickable(d, false);
        dot_objs[i] = d;
    }

    tileview_obj = lv_tileview_create(lv_screen_active());
    lv_obj_set_size(tileview_obj, screen_w, grid_h);
    lv_obj_set_pos(tileview_obj, 0, g_top_bar_h);
    lv_obj_set_style_bg_opa(tileview_obj, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(tileview_obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(tileview_obj, LV_DIR_HOR);
    lv_obj_set_scroll_snap_y(tileview_obj, LV_SCROLL_SNAP_NONE);
    lv_obj_add_event_cb(tileview_obj, scroll_end_cb, LV_EVENT_SCROLL_END, NULL);

    for(int p = 0; p < page_count; p++) {
        lv_obj_t * tile = lv_tileview_add_tile(tileview_obj, p, 0, LV_DIR_HOR);
        lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
        lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_scrollable(tile, false);

        for(int i = p * g_per_page;
            i < (p + 1) * g_per_page && i < app_count; i++) {
            create_cell_at(tile, &apps[i], 0, 0);
        }
    }

    return 0;
}

static void update_page_indicator(int page)
{
    current_page = page;
    int screen_w = lv_obj_get_width(lv_screen_active());
    int screen_h = lv_obj_get_height(lv_screen_active());

    for(int i = 0; i < page_count; i++) {
        int active = i == page;
        int dot_x = i * PAGE_DOT_GAP - ((page_count - 1) * PAGE_DOT_GAP) / 2;
        int dot_w = active ? PAGE_DOT_ACTIVE_W : PAGE_DOT_SIZE;

        lv_obj_set_size(dot_objs[i], dot_w, PAGE_DOT_SIZE);
        lv_obj_set_style_bg_opa(dot_objs[i], active ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_set_pos(dot_objs[i], screen_w / 2 + dot_x - dot_w / 2,
                       screen_h - PAGE_DOT_BOTTOM - PAGE_DOT_SIZE);
        lv_obj_move_to_index(dot_objs[i], -1);
    }
}

static void layout_launcher(int screen_w, int screen_h)
{
    compute_layout(screen_w, screen_h);
    int is_portrait = screen_h > screen_w;

    layout_wallpaper(screen_w, screen_h);

    int grid_h = screen_h - g_top_bar_h - g_dots_h;
    if(grid_h < 1) grid_h = 1;

    if(tileview_obj != NULL) {
        lv_obj_set_size(tileview_obj, screen_w, grid_h);
        lv_obj_set_pos(tileview_obj, 0, g_top_bar_h);
    }

    int margin_x = (screen_w - g_cols * g_cell_w) / 2 + 4;
    int margin_y = 8;
    int row_gap = 0;
    int bottom_blank_h = is_portrait ? 120 : 0;
    int icon_grid_h = grid_h - bottom_blank_h;
    if(is_portrait && icon_grid_h > g_rows * g_cell_h) {
        row_gap = (icon_grid_h - g_rows * g_cell_h) / (g_rows + 1);
        margin_y = row_gap;
    }

    for(int i = 0; i < app_count; i++) {
        app_info_t * app = &apps[i];
        if(app->cell == NULL) continue;

        int idx_in_page = i % g_per_page;
        int col = idx_in_page % g_cols;
        int row = idx_in_page / g_cols;
        int x;
        int y;

        if(is_portrait) {
            x = margin_x + col * g_cell_w;
            y = margin_y + row * (g_cell_h + row_gap);
        }
        else {
            int page = i / g_per_page;
            int page_start = page * g_per_page;
            int items_on_page = app_count - page_start;
            if(items_on_page > g_per_page) items_on_page = g_per_page;

            int used_rows = (items_on_page + g_cols - 1) / g_cols;
            int items_in_row = items_on_page - row * g_cols;
            if(items_in_row > g_cols) items_in_row = g_cols;

            int row_width = items_in_row * g_cell_w;
            x = (screen_w - row_width) / 2 + 4 + col * g_cell_w;
            y = (grid_h - used_rows * g_cell_h) / 2 + row * g_cell_h;
            if(y < 8) y = 8;
        }

        lv_obj_set_size(app->cell, g_cell_w - 8, g_cell_h - 8);
        lv_obj_set_pos(app->cell, x, y);
        lv_obj_set_size(app->icon_obj, g_icon_size, g_icon_size);
        lv_obj_align(app->icon_obj, LV_ALIGN_TOP_MID, 0, 4);
        lv_obj_set_size(app->label_obj, g_cell_w - 16, 18);
        lv_obj_align(app->label_obj, LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_align(app->launch_badge, LV_ALIGN_TOP_MID, g_icon_size / 2 - 8, 0);
    }

    if(tileview_obj != NULL) {
        lv_obj_update_layout(tileview_obj);
        lv_tileview_set_tile_by_index(tileview_obj, current_page, 0, LV_ANIM_OFF);
    }
    update_page_indicator(current_page);
}

static void screen_size_changed_cb(lv_event_t * e)
{
    lv_obj_t * screen = lv_event_get_target_obj(e);
    int screen_w = lv_obj_get_width(screen);
    int screen_h = lv_obj_get_height(screen);

    compute_layout(screen_w, screen_h);

    int new_rows;
    int new_per_page;
    int new_page_count;
    compute_paging(screen_w, screen_h, &new_rows, &new_per_page, &new_page_count);

    if(new_per_page != g_per_page || new_page_count != page_count) {
        destroy_launcher_grid();
        g_rows = new_rows;
        g_per_page = new_per_page;
        page_count = new_page_count;
        if(current_page >= page_count) current_page = page_count - 1;
        if(create_launcher_grid(screen_w, screen_h) != 0) return;
    }
    else {
        g_rows = new_rows;
    }

    layout_launcher(screen_w, screen_h);
}

static void scroll_end_cb(lv_event_t * e)
{
    (void)e;
    lv_coord_t sx = lv_obj_get_scroll_x(tileview_obj);
    lv_coord_t tw = lv_obj_get_width(tileview_obj);
    int page = (int)((sx + tw / 2) / tw);
    if(page < 0) page = 0;
    if(page >= page_count) page = page_count - 1;

    update_page_indicator(page);
}

/********************** Public API **********************/

void launcher_create(void)
{
    scan_apps();
    LV_LOG_USER("launcher: found %d apps", app_count);
    lv_timer_create(reap_finished_apps, 250, NULL);

    const char * control_socket = getenv("LV_PHONE_CONTROL_SOCKET");
    if(control_socket == NULL || control_socket[0] == 0) {
        control_socket = DEFAULT_CONTROL_SOCKET;
    }
    if(launcher_control_start(control_socket, request_home, NULL) == 0) {
        LV_LOG_USER("launcher: control socket %s", control_socket);
    }
    else {
        LV_LOG_WARN("launcher: could not create control socket %s: %s",
                    control_socket, strerror(errno));
    }

    lv_display_t * disp = lv_display_get_default();
    int scr_w = lv_display_get_horizontal_resolution(disp);
    int scr_h = lv_display_get_vertical_resolution(disp);

    /* compute adaptive layout */
    compute_layout(scr_w, scr_h);

    compute_paging(scr_w, scr_h, &g_rows, &g_per_page, &page_count);

    LV_LOG_USER("launcher: screen %dx%d, cols=%d, cell=%dx%d, icon=%d, rows=%d, pages=%d",
                scr_w, scr_h, g_cols, g_cell_w, g_cell_h, g_icon_size, g_rows, page_count);

    /* ---- AMOLED dark background ---- */
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_obj_set_style_bg_opa(lv_screen_active(), LV_OPA_COVER, 0);
    lv_obj_set_scrollable(lv_screen_active(), false);

    create_wallpaper(scr_w, scr_h);

    if(create_launcher_grid(scr_w, scr_h) != 0) return;

    layout_launcher(scr_w, scr_h);
    lv_obj_add_event_cb(lv_screen_active(), screen_size_changed_cb,
                        LV_EVENT_SIZE_CHANGED, NULL);

    startup_refresh_started = lv_tick_get();
    lv_timer_create(refresh_during_startup, STARTUP_REFRESH_PERIOD_MS, NULL);
}
