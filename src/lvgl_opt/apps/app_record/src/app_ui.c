#include "app_ui.h"
#include "recorder_audio.h"

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

#define COLOR_BG          0x101413
#define COLOR_SURFACE     0x191E1C
#define COLOR_SURFACE_ALT 0x242B28
#define COLOR_TEXT        0xF5F2EC
#define COLOR_MUTED       0x929C97
#define COLOR_LINE        0x343C39
#define COLOR_RED         0xF36F62
#define COLOR_RED_DARK    0xB8473F
#define COLOR_MINT        0x61D4B0
#define COLOR_AMBER       0xE8B85B

#define RECORDING_LIMIT 8
#define RECORD_PATH_MAX 512
#define WAVE_BAR_COUNT 32
#define AUDIO_DEVICE_LIMIT 8

typedef struct {
    char path[RECORD_PATH_MAX];
    char name[72];
    char detail[64];
    uint32_t duration_ms;
    time_t modified;
} recording_t;

typedef struct {
    char devices[AUDIO_DEVICE_LIMIT][80];
    char labels[AUDIO_DEVICE_LIMIT][96];
    char options[AUDIO_DEVICE_LIMIT * 96];
    int count;
    int initial;
} audio_device_list_t;

static recorder_audio_t * audio;
static recording_t recordings[RECORDING_LIMIT];
static int recording_count;
static int playing_index = -1;
static int pending_delete = -1;
static bool landscape_layout;
static char recording_directory[RECORD_PATH_MAX];
static char active_recording_path[RECORD_PATH_MAX];
static audio_device_list_t capture_devices;
static audio_device_list_t playback_devices;

static lv_obj_t * screen;
static lv_obj_t * header;
static lv_obj_t * workspace;
static lv_obj_t * recorder_panel;
static lv_obj_t * library_panel;
static lv_obj_t * waveform;
static lv_obj_t * controls;
static lv_obj_t * state_dot;
static lv_obj_t * state_label;
static lv_obj_t * timer_label;
static lv_obj_t * hint_label;
static lv_obj_t * level_bar;
static lv_obj_t * record_button;
static lv_obj_t * record_icon;
static lv_obj_t * pause_button;
static lv_obj_t * pause_icon;
static lv_obj_t * stop_button;
static lv_obj_t * capture_dropdown;
static lv_obj_t * playback_dropdown;
static lv_obj_t * library_list;
static lv_obj_t * library_count_label;
static lv_obj_t * play_icons[RECORDING_LIMIT];
static lv_obj_t * delete_icons[RECORDING_LIMIT];
static lv_obj_t * wave_bars[WAVE_BAR_COUNT];
static lv_font_t ui_font_14;
static lv_font_t ui_font_20;
static bool fonts_initialized;

static void create_layout(void);
static void rebuild_library(void);

static void add_audio_device(audio_device_list_t * list, const char * device,
                             const char * label)
{
    if(list->count >= AUDIO_DEVICE_LIMIT) return;
    snprintf(list->devices[list->count], sizeof(list->devices[0]), "%s", device);
    snprintf(list->labels[list->count], sizeof(list->labels[0]), "%s", label);
    if(list->count > 0)
        strncat(list->options, "\n",
                sizeof(list->options) - strlen(list->options) - 1);
    strncat(list->options, list->labels[list->count],
            sizeof(list->options) - strlen(list->options) - 1);
    list->count++;
}

static void scan_audio_devices(void)
{
    typedef struct {
        int number;
        char id[64];
    } card_info_t;
    card_info_t cards[AUDIO_DEVICE_LIMIT];
    int card_count = 0;

    memset(&capture_devices, 0, sizeof(capture_devices));
    memset(&playback_devices, 0, sizeof(playback_devices));

    FILE * card_file = fopen("/proc/asound/cards", "r");
    char line[256];
    while(card_file != NULL && card_count < AUDIO_DEVICE_LIMIT &&
          fgets(line, sizeof(line), card_file) != NULL) {
        int card_number;
        char card_id[64];
        if(sscanf(line, " %d [%63[^]]", &card_number, card_id) != 2) continue;
        size_t id_length = strlen(card_id);
        while(id_length > 0 && card_id[id_length - 1] == ' ') card_id[--id_length] = '\0';
        if(id_length == 0) continue;
        cards[card_count].number = card_number;
        snprintf(cards[card_count].id, sizeof(cards[card_count].id), "%s", card_id);
        card_count++;
    }
    if(card_file != NULL) fclose(card_file);

    FILE * pcm = fopen("/proc/asound/pcm", "r");
    while(pcm != NULL && fgets(line, sizeof(line), pcm) != NULL) {
        int card_number;
        int device_number;
        if(sscanf(line, " %d-%d:", &card_number, &device_number) != 2) continue;
        const char * card_id = NULL;
        for(int i = 0; i < card_count; i++) {
            if(cards[i].number == card_number) {
                card_id = cards[i].id;
                break;
            }
        }
        if(card_id == NULL) continue;

        char device[80];
        char label[96];
        snprintf(device, sizeof(device), "plughw:CARD=%s,DEV=%d",
                 card_id, device_number);
        snprintf(label, sizeof(label), "%s  (%d,%d)",
                 card_id, card_number, device_number);
        if(strstr(line, "capture") != NULL)
            add_audio_device(&capture_devices, device, label);
        if(strstr(line, "playback") != NULL)
            add_audio_device(&playback_devices, device, label);
    }
    if(pcm != NULL) fclose(pcm);

    if(capture_devices.count == 0)
        add_audio_device(&capture_devices, RECORDER_AUDIO_DEFAULT_DEVICE,
                         "Default microphone");
    if(playback_devices.count == 0)
        add_audio_device(&playback_devices, RECORDER_AUDIO_DEFAULT_DEVICE,
                         "Default speaker");
}

static int selected_device(lv_obj_t * dropdown, const audio_device_list_t * list)
{
    if(dropdown == NULL || list->count == 0) return 0;
    uint32_t selected = lv_dropdown_get_selected(dropdown);
    return selected < (uint32_t)list->count ? (int)selected : 0;
}

static void select_preferred_device(audio_device_list_t * list,
                                    const char * preferred, const char * label)
{
    list->initial = 0;
    for(int i = 0; i < list->count; i++) {
        if(strcmp(preferred, list->devices[i]) == 0) {
            list->initial = i;
            return;
        }
    }
    int previous_count = list->count;
    add_audio_device(list, preferred, label);
    if(list->count > previous_count) list->initial = list->count - 1;
}

static void audio_device_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    if(state == RECORDER_AUDIO_RECORDING || state == RECORDER_AUDIO_RECORD_PAUSED ||
       state == RECORDER_AUDIO_PLAYING || state == RECORDER_AUDIO_PLAY_PAUSED) {
        lv_label_set_text(hint_label, "Stop audio before changing device");
        return;
    }
    int capture = selected_device(capture_dropdown, &capture_devices);
    int playback = selected_device(playback_dropdown, &playback_devices);
    recorder_audio_stop(audio);
    if(recorder_audio_set_devices(audio, capture_devices.devices[capture],
                                  playback_devices.devices[playback]) == 0) {
        capture_devices.initial = capture;
        playback_devices.initial = playback;
        lv_label_set_text_fmt(hint_label, "Input %s  |  Output %s",
                              capture_devices.labels[capture],
                              playback_devices.labels[playback]);
    }
    else {
        lv_dropdown_set_selected(capture_dropdown,
                                 (uint32_t)capture_devices.initial);
        lv_dropdown_set_selected(playback_dropdown,
                                 (uint32_t)playback_devices.initial);
        lv_label_set_text(hint_label, "Could not change audio devices");
    }
}

static void init_fonts(void)
{
    if(fonts_initialized) return;
    ui_font_14 = lv_font_montserrat_14;
    ui_font_14.fallback = &lv_font_source_han_sans_sc_14_cjk;
    ui_font_20 = lv_font_montserrat_20;
    ui_font_20.fallback = &lv_font_source_han_sans_sc_14_cjk;
    fonts_initialized = true;
}

static void set_plain(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static void style_panel(lv_obj_t * panel)
{
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
}

static void style_button(lv_obj_t * button, uint32_t color, int32_t radius)
{
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_LINE), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_radius(button, radius, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
}

static lv_obj_t * create_icon_button(lv_obj_t * parent, int32_t size,
                                     const char * symbol, uint32_t color,
                                     lv_event_cb_t callback, lv_obj_t ** icon_out)
{
    lv_obj_t * button = lv_button_create(parent);
    lv_obj_set_size(button, size, size);
    lv_obj_set_flex_grow(button, 0);
    style_button(button, color, LV_RADIUS_CIRCLE);
    if(callback != NULL) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    lv_obj_t * icon = lv_label_create(button);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(icon);
    if(icon_out != NULL) *icon_out = icon;
    return button;
}

static void format_time(char * buffer, size_t size, uint32_t milliseconds)
{
    uint32_t seconds = milliseconds / 1000U;
    snprintf(buffer, size, "%02lu:%02lu",
             (unsigned long)(seconds / 60U), (unsigned long)(seconds % 60U));
}

static int compare_recordings(const void * left, const void * right)
{
    const recording_t * first = left;
    const recording_t * second = right;
    if(first->modified < second->modified) return 1;
    if(first->modified > second->modified) return -1;
    return strcasecmp(first->name, second->name);
}

static void make_display_name(char * destination, size_t size, const char * filename)
{
    const char * extension = strrchr(filename, '.');
    size_t length = extension ? (size_t)(extension - filename) : strlen(filename);
    if(length >= size) length = size - 1;
    memcpy(destination, filename, length);
    destination[length] = '\0';
    for(size_t i = 0; destination[i] != '\0'; i++) {
        if(destination[i] == '_') destination[i] = ' ';
    }
}

static void scan_recordings(void)
{
    recording_count = 0;
    DIR * directory = opendir(recording_directory);
    if(directory == NULL) return;

    struct dirent * entry;
    while((entry = readdir(directory)) != NULL) {
        const char * extension = strrchr(entry->d_name, '.');
        if(extension == NULL || strcasecmp(extension, ".wav") != 0) continue;

        recording_t item;
        memset(&item, 0, sizeof(item));
        int written = snprintf(item.path, sizeof(item.path), "%s/%s",
                               recording_directory, entry->d_name);
        if(written < 0 || (size_t)written >= sizeof(item.path)) continue;
        if(recorder_audio_probe_wav(item.path, &item.duration_ms) != 0) continue;

        struct stat file_info;
        if(stat(item.path, &file_info) == 0) item.modified = file_info.st_mtime;
        make_display_name(item.name, sizeof(item.name), entry->d_name);

        char duration[16];
        char date[32] = "Local recording";
        format_time(duration, sizeof(duration), item.duration_ms);
        struct tm local_time;
        if(localtime_r(&item.modified, &local_time) != NULL)
            strftime(date, sizeof(date), "%b %d  %H:%M", &local_time);
        snprintf(item.detail, sizeof(item.detail), "%s   |   %s", date, duration);
        if(recording_count < RECORDING_LIMIT) {
            recordings[recording_count++] = item;
        }
        else {
            int oldest = 0;
            for(int i = 1; i < RECORDING_LIMIT; i++) {
                if(recordings[i].modified < recordings[oldest].modified)
                    oldest = i;
            }
            if(item.modified > recordings[oldest].modified)
                recordings[oldest] = item;
        }
    }
    closedir(directory);
    qsort(recordings, (size_t)recording_count, sizeof(recordings[0]), compare_recordings);
}

static void update_header(recorder_audio_state_t state)
{
    const char * text = "Ready";
    uint32_t color = COLOR_MINT;
    if(state == RECORDER_AUDIO_RECORDING) {
        text = "Recording";
        color = COLOR_RED;
    }
    else if(state == RECORDER_AUDIO_RECORD_PAUSED ||
            state == RECORDER_AUDIO_PLAY_PAUSED) {
        text = "Paused";
        color = COLOR_AMBER;
    }
    else if(state == RECORDER_AUDIO_PLAYING) {
        text = "Playing";
        color = COLOR_MINT;
    }
    else if(state == RECORDER_AUDIO_ERROR) {
        text = "Audio error";
        color = COLOR_RED;
    }
    lv_label_set_text(state_label, text);
    lv_obj_set_style_bg_color(state_dot, lv_color_hex(color), 0);
}

static void update_controls(recorder_audio_state_t state)
{
    bool recording = state == RECORDER_AUDIO_RECORDING ||
                     state == RECORDER_AUDIO_RECORD_PAUSED;
    bool paused = state == RECORDER_AUDIO_RECORD_PAUSED;
    bool audio_active = recording || state == RECORDER_AUDIO_PLAYING ||
                        state == RECORDER_AUDIO_PLAY_PAUSED;

    lv_label_set_text(record_icon, recording ? LV_SYMBOL_STOP : LV_SYMBOL_AUDIO);
    lv_label_set_text(pause_icon, paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    lv_obj_set_style_bg_color(record_button,
                              lv_color_hex(recording ? COLOR_RED_DARK : COLOR_RED), 0);
    if(recording) {
        lv_obj_clear_state(pause_button, LV_STATE_DISABLED);
        lv_obj_clear_state(stop_button, LV_STATE_DISABLED);
    }
    else {
        lv_obj_add_state(pause_button, LV_STATE_DISABLED);
        lv_obj_add_state(stop_button, LV_STATE_DISABLED);
    }
    if(audio_active) {
        lv_obj_add_state(capture_dropdown, LV_STATE_DISABLED);
        lv_obj_add_state(playback_dropdown, LV_STATE_DISABLED);
    }
    else {
        lv_obj_clear_state(capture_dropdown, LV_STATE_DISABLED);
        lv_obj_clear_state(playback_dropdown, LV_STATE_DISABLED);
    }
}

static int ensure_recording_directory(void)
{
    struct stat info;
    if(stat(recording_directory, &info) == 0)
        return S_ISDIR(info.st_mode) ? 0 : -1;
    if(mkdir(recording_directory, 0755) == 0 || errno == EEXIST) return 0;
    return -1;
}

static int create_recording_path(void)
{
    time_t now = time(NULL);
    struct tm local_time;
    if(localtime_r(&now, &local_time) == NULL) return -1;
    char filename[80];
    if(strftime(filename, sizeof(filename), "Recording_%Y%m%d_%H%M%S.wav",
                &local_time) == 0) return -1;
    int written = snprintf(active_recording_path, sizeof(active_recording_path),
                           "%s/%s", recording_directory, filename);
    return written > 0 && (size_t)written < sizeof(active_recording_path) ? 0 : -1;
}

static void stop_active(void)
{
    recorder_audio_stop(audio);
    playing_index = -1;
    for(int i = 0; i < recording_count; i++)
        if(play_icons[i] != NULL) lv_label_set_text(play_icons[i], LV_SYMBOL_PLAY);
    pending_delete = -1;
    scan_recordings();
    rebuild_library();
    update_header(RECORDER_AUDIO_IDLE);
    update_controls(RECORDER_AUDIO_IDLE);
    lv_label_set_text(hint_label, "Tap the microphone to start");
}

static void record_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    if(state == RECORDER_AUDIO_RECORDING || state == RECORDER_AUDIO_RECORD_PAUSED) {
        stop_active();
        return;
    }

    recorder_audio_stop(audio);
    playing_index = -1;
    for(int i = 0; i < recording_count; i++)
        if(play_icons[i] != NULL) lv_label_set_text(play_icons[i], LV_SYMBOL_PLAY);
    if(ensure_recording_directory() != 0 || create_recording_path() != 0) {
        lv_label_set_text(hint_label, "Cannot open the recording folder");
        return;
    }
    if(recorder_audio_start_recording(audio, active_recording_path) == 0) {
        lv_label_set_text(hint_label, "Mono MIC  |  48 kHz WAV");
        update_header(RECORDER_AUDIO_RECORDING);
        update_controls(RECORDER_AUDIO_RECORDING);
    }
}

static void pause_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    if(state == RECORDER_AUDIO_RECORDING)
        recorder_audio_set_paused(audio, true);
    else if(state == RECORDER_AUDIO_RECORD_PAUSED)
        recorder_audio_set_paused(audio, false);
    state = recorder_audio_get_state(audio);
    update_header(state);
    update_controls(state);
    lv_label_set_text(hint_label, state == RECORDER_AUDIO_RECORD_PAUSED ?
                      "Recording paused" : "Mono MIC  |  48 kHz WAV");
}

static void stop_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    stop_active();
}

static void playback_clicked(lv_event_t * event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    if(index < 0 || index >= recording_count) return;
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    if(state == RECORDER_AUDIO_RECORDING || state == RECORDER_AUDIO_RECORD_PAUSED) {
        lv_label_set_text(hint_label, "Stop recording before playback");
        return;
    }

    if(playing_index == index && state == RECORDER_AUDIO_PLAYING) {
        recorder_audio_set_paused(audio, true);
        lv_label_set_text(play_icons[index], LV_SYMBOL_PLAY);
        update_header(RECORDER_AUDIO_PLAY_PAUSED);
        update_controls(RECORDER_AUDIO_PLAY_PAUSED);
        return;
    }
    if(playing_index == index && state == RECORDER_AUDIO_PLAY_PAUSED) {
        recorder_audio_set_paused(audio, false);
        lv_label_set_text(play_icons[index], LV_SYMBOL_PAUSE);
        update_header(RECORDER_AUDIO_PLAYING);
        update_controls(RECORDER_AUDIO_PLAYING);
        return;
    }

    recorder_audio_stop(audio);
    playing_index = index;
    for(int i = 0; i < recording_count; i++)
        if(play_icons[i] != NULL) lv_label_set_text(play_icons[i], LV_SYMBOL_PLAY);
    if(recorder_audio_start_playback(audio, recordings[index].path) == 0) {
        lv_label_set_text(play_icons[index], LV_SYMBOL_PAUSE);
        lv_label_set_text(hint_label, recordings[index].name);
        update_header(RECORDER_AUDIO_PLAYING);
        update_controls(RECORDER_AUDIO_PLAYING);
    }
}

static void delete_clicked(lv_event_t * event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    if(index < 0 || index >= recording_count) return;
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    if(state == RECORDER_AUDIO_RECORDING || state == RECORDER_AUDIO_RECORD_PAUSED) {
        lv_label_set_text(hint_label, "Stop recording before deleting");
        return;
    }
    if(pending_delete != index) {
        if(pending_delete >= 0 && pending_delete < recording_count &&
           delete_icons[pending_delete] != NULL) {
            lv_label_set_text(delete_icons[pending_delete], LV_SYMBOL_TRASH);
            lv_obj_set_style_text_color(delete_icons[pending_delete],
                                        lv_color_hex(COLOR_MUTED), 0);
        }
        pending_delete = index;
        lv_label_set_text(delete_icons[index], LV_SYMBOL_OK);
        lv_obj_set_style_text_color(delete_icons[index], lv_color_hex(COLOR_RED), 0);
        lv_label_set_text(hint_label, "Tap the check again to delete");
        return;
    }

    if(state == RECORDER_AUDIO_PLAYING || state == RECORDER_AUDIO_PLAY_PAUSED)
        recorder_audio_stop(audio);
    if(unlink(recordings[index].path) != 0) {
        lv_label_set_text(hint_label, "Could not delete this recording");
        return;
    }
    playing_index = -1;
    pending_delete = -1;
    scan_recordings();
    rebuild_library();
    update_controls(RECORDER_AUDIO_IDLE);
    lv_label_set_text(hint_label, "Recording deleted");
}

static void create_library_row(lv_obj_t * parent, int index)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 72);
    set_plain(row);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_hor(row, 4, 0);
    lv_obj_set_style_pad_ver(row, 9, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 12, 0);

    lv_obj_t * play = create_icon_button(row, 44, LV_SYMBOL_PLAY,
                                         COLOR_SURFACE_ALT, NULL, &play_icons[index]);
    lv_obj_add_event_cb(play, playback_clicked, LV_EVENT_CLICKED,
                        (void *)(intptr_t)index);

    lv_obj_t * text = lv_obj_create(row);
    set_plain(text);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, 4, 0);

    lv_obj_t * name = lv_label_create(text);
    lv_label_set_text(name, recordings[index].name);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(name, lv_pct(100));
    lv_obj_set_style_text_color(name, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * detail = lv_label_create(text);
    lv_label_set_text(detail, recordings[index].detail);
    lv_label_set_long_mode(detail, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(detail, lv_pct(100));
    lv_obj_set_style_text_font(detail, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(detail, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * remove = lv_button_create(row);
    lv_obj_set_size(remove, 42, 42);
    style_button(remove, COLOR_SURFACE, 6);
    lv_obj_add_event_cb(remove, delete_clicked, LV_EVENT_CLICKED,
                        (void *)(intptr_t)index);
    delete_icons[index] = lv_label_create(remove);
    lv_label_set_text(delete_icons[index], LV_SYMBOL_TRASH);
    lv_obj_set_style_text_color(delete_icons[index], lv_color_hex(COLOR_MUTED), 0);
    lv_obj_center(delete_icons[index]);
}

static void rebuild_library(void)
{
    if(library_list == NULL) return;
    if(library_count_label != NULL)
        lv_label_set_text_fmt(library_count_label, "%d saved", recording_count);
    lv_obj_clean(library_list);
    memset(play_icons, 0, sizeof(play_icons));
    memset(delete_icons, 0, sizeof(delete_icons));

    if(recording_count == 0) {
        lv_obj_t * empty = lv_label_create(library_list);
        lv_label_set_text(empty, LV_SYMBOL_AUDIO "\n\nNo recordings yet");
        lv_obj_set_width(empty, lv_pct(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(COLOR_MUTED), 0);
        lv_obj_set_style_pad_top(empty, 48, 0);
        return;
    }
    for(int i = 0; i < recording_count; i++) create_library_row(library_list, i);
}

static void create_header(lv_obj_t * parent)
{
    header = lv_obj_create(parent);
    lv_obj_set_size(header, lv_pct(100), 78);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_ver(header, 12, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t * title_group = lv_obj_create(header);
    set_plain(title_group);
    lv_obj_set_height(title_group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(title_group, 1);
    lv_obj_set_flex_flow(title_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_group, 3, 0);

    lv_obj_t * title = lv_label_create(title_group);
    lv_label_set_text(title, "Recorder");
    lv_obj_set_style_text_font(title, &ui_font_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_t * subtitle = lv_label_create(title_group);
    lv_label_set_text(subtitle, "Mono microphone");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * status = lv_obj_create(header);
    lv_obj_set_size(status, 104, 34);
    lv_obj_set_style_bg_color(status, lv_color_hex(COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_bg_opa(status, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status, 0, 0);
    lv_obj_set_style_radius(status, 6, 0);
    lv_obj_set_style_pad_hor(status, 9, 0);
    lv_obj_set_style_pad_ver(status, 0, 0);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status, 7, 0);
    lv_obj_set_scrollable(status, false);

    state_dot = lv_obj_create(status);
    lv_obj_set_size(state_dot, 8, 8);
    lv_obj_set_style_radius(state_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(state_dot, lv_color_hex(COLOR_MINT), 0);
    lv_obj_set_style_bg_opa(state_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(state_dot, 0, 0);
    lv_obj_set_style_pad_all(state_dot, 0, 0);
    state_label = lv_label_create(status);
    lv_label_set_text(state_label, "Ready");
    lv_obj_set_style_text_color(state_label, lv_color_hex(COLOR_TEXT), 0);
}

static lv_obj_t * create_device_selector(lv_obj_t * parent, const char * caption,
                                         audio_device_list_t * devices)
{
    lv_obj_t * row = lv_obj_create(parent);
    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 42);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);

    lv_obj_t * label = lv_label_create(row);
    lv_label_set_text(label, caption);
    lv_obj_set_width(label, 86);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * dropdown = lv_dropdown_create(row);
    lv_obj_set_width(dropdown, 0);
    lv_obj_set_height(dropdown, 42);
    lv_obj_set_flex_grow(dropdown, 1);
    lv_dropdown_set_options(dropdown, devices->options);
    lv_dropdown_set_selected(dropdown, (uint32_t)devices->initial);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_bg_color(dropdown, lv_color_hex(COLOR_LINE), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(dropdown, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(dropdown, &lv_font_montserrat_12, 0);
    lv_obj_set_style_border_width(dropdown, 1, 0);
    lv_obj_set_style_border_color(dropdown, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_radius(dropdown, 6, 0);
    lv_obj_add_event_cb(dropdown, audio_device_changed, LV_EVENT_VALUE_CHANGED, NULL);
    return dropdown;
}

static lv_obj_t * create_recorder_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = lv_obj_create(parent);
    style_panel(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(panel, false);

    lv_obj_t * source = lv_label_create(panel);
    lv_label_set_text(source, "48 kHz   |   16-bit   |   Dual-mono WAV");
    lv_obj_set_width(source, lv_pct(100));
    lv_obj_set_style_text_align(source, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(source, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(source, lv_color_hex(COLOR_MUTED), 0);

    capture_dropdown = create_device_selector(panel, "MIC INPUT", &capture_devices);
    playback_dropdown = create_device_selector(panel, "OUTPUT", &playback_devices);

    waveform = lv_obj_create(panel);
    set_plain(waveform);
    lv_obj_set_width(waveform, lv_pct(100));
    lv_obj_set_flex_flow(waveform, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(waveform, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    for(int i = 0; i < WAVE_BAR_COUNT; i++) {
        wave_bars[i] = lv_obj_create(waveform);
        lv_obj_set_width(wave_bars[i], 4);
        lv_obj_set_height(wave_bars[i], 8 + (i % 5) * 3);
        lv_obj_set_style_radius(wave_bars[i], 2, 0);
        lv_obj_set_style_bg_color(wave_bars[i], lv_color_hex(COLOR_LINE), 0);
        lv_obj_set_style_bg_opa(wave_bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(wave_bars[i], 0, 0);
        lv_obj_set_style_pad_all(wave_bars[i], 0, 0);
    }

    timer_label = lv_label_create(panel);
    lv_label_set_text(timer_label, "00:00");
    lv_obj_set_style_text_font(timer_label, &ui_font_20, 0);
    lv_obj_set_style_text_color(timer_label, lv_color_hex(COLOR_TEXT), 0);

    level_bar = lv_bar_create(panel);
    lv_obj_set_size(level_bar, lv_pct(78), 5);
    lv_bar_set_range(level_bar, 0, 100);
    lv_bar_set_value(level_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(level_bar, lv_color_hex(COLOR_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(level_bar, lv_color_hex(COLOR_MINT), LV_PART_INDICATOR);
    lv_obj_set_style_radius(level_bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(level_bar, 3, LV_PART_INDICATOR);

    controls = lv_obj_create(panel);
    set_plain(controls);
    lv_obj_set_width(controls, lv_pct(100));
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    pause_button = create_icon_button(controls, 50, LV_SYMBOL_PAUSE,
                                      COLOR_SURFACE_ALT, pause_clicked, &pause_icon);
    record_button = create_icon_button(controls, 82,
                                       LV_SYMBOL_AUDIO, COLOR_RED, record_clicked,
                                       &record_icon);
    stop_button = create_icon_button(controls, 50, LV_SYMBOL_STOP,
                                     COLOR_SURFACE_ALT, stop_clicked, NULL);

    hint_label = lv_label_create(panel);
    lv_label_set_text(hint_label, "Tap the microphone to start");
    lv_obj_set_width(hint_label, lv_pct(100));
    lv_label_set_long_mode(hint_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(hint_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(hint_label, lv_color_hex(COLOR_MUTED), 0);
    return panel;
}

static lv_obj_t * create_library_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = lv_obj_create(parent);
    style_panel(panel);
    lv_obj_set_style_pad_row(panel, 10, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(panel, false);

    lv_obj_t * heading_row = lv_obj_create(panel);
    set_plain(heading_row);
    lv_obj_set_size(heading_row, lv_pct(100), 30);
    lv_obj_set_flex_flow(heading_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(heading_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t * heading = lv_label_create(heading_row);
    lv_label_set_text(heading, "RECORDINGS");
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(heading, lv_color_hex(COLOR_MUTED), 0);
    library_count_label = lv_label_create(heading_row);
    lv_label_set_text_fmt(library_count_label, "%d saved", recording_count);
    lv_obj_set_style_text_color(library_count_label, lv_color_hex(COLOR_MUTED), 0);

    library_list = lv_obj_create(panel);
    set_plain(library_list);
    lv_obj_set_width(library_list, lv_pct(100));
    lv_obj_set_height(library_list, 0);
    lv_obj_set_flex_grow(library_list, 1);
    lv_obj_set_flex_flow(library_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(library_list, LV_DIR_VER);
    lv_obj_set_scrollable(library_list, true);
    lv_obj_set_scrollbar_mode(library_list, LV_SCROLLBAR_MODE_AUTO);
    rebuild_library();
    return panel;
}

/* ROTATION_PATCH: Resize existing controls without rebuilding the screen. */
static void layout_ui(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    landscape_layout = width > height;

    lv_obj_set_style_pad_hor(header, landscape_layout ? 24 : 18, 0);
    lv_obj_set_style_pad_all(workspace, landscape_layout ? 16 : 18, 0);
    lv_obj_set_style_pad_row(workspace, landscape_layout ? 16 : 14, 0);
    lv_obj_set_style_pad_column(workspace, landscape_layout ? 16 : 14, 0);
    lv_obj_set_flex_flow(workspace, landscape_layout ? LV_FLEX_FLOW_ROW :
                                                    LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(recorder_panel, landscape_layout ? 18 : 20, 0);
    lv_obj_set_style_pad_row(recorder_panel, landscape_layout ? 12 : 18, 0);
    lv_obj_set_height(waveform, landscape_layout ? 92 : 150);
    lv_obj_set_height(controls, landscape_layout ? 72 : 88);
    lv_obj_set_style_pad_column(controls, landscape_layout ? 18 : 24, 0);
    int32_t button_size = landscape_layout ? 70 : 82;
    lv_obj_set_size(record_button, button_size, button_size);
    lv_obj_set_style_pad_all(library_panel, landscape_layout ? 16 : 18, 0);

    if(landscape_layout) {
        lv_obj_set_size(recorder_panel, lv_pct(43), lv_pct(100));
        lv_obj_set_size(library_panel, 0, lv_pct(100));
    }
    else {
        lv_obj_set_size(recorder_panel, lv_pct(100), 575);
        lv_obj_set_size(library_panel, lv_pct(100), 0);
    }
    lv_obj_set_flex_grow(library_panel, 1);

    /* Fit the existing bars before the next audio timer update. */
    for(int i = 0; i < WAVE_BAR_COUNT; i++) {
        lv_obj_set_style_max_height(wave_bars[i], landscape_layout ? 78 : 130, 0);
    }
    lv_obj_invalidate(screen);
}

static void create_layout(void)
{
    lv_obj_clean(screen);
    memset(wave_bars, 0, sizeof(wave_bars));
    library_list = NULL;
    library_count_label = NULL;
    capture_dropdown = NULL;
    playback_dropdown = NULL;
    pending_delete = -1;

    create_header(screen);
    workspace = lv_obj_create(screen);
    set_plain(workspace);
    lv_obj_set_width(workspace, lv_pct(100));
    lv_obj_set_height(workspace, 0);
    lv_obj_set_flex_grow(workspace, 1);
    lv_obj_set_scrollable(workspace, false);

    recorder_panel = create_recorder_panel(workspace);
    library_panel = create_library_panel(workspace);
    layout_ui();

    recorder_audio_state_t state = recorder_audio_get_state(audio);
    update_header(state);
    update_controls(state);
    if(state == RECORDER_AUDIO_RECORDING)
        lv_label_set_text(hint_label, "Mono MIC  |  48 kHz WAV");
    else if(state == RECORDER_AUDIO_RECORD_PAUSED)
        lv_label_set_text(hint_label, "Recording paused");
    else if((state == RECORDER_AUDIO_PLAYING ||
             state == RECORDER_AUDIO_PLAY_PAUSED) &&
            playing_index >= 0 && playing_index < recording_count)
        lv_label_set_text(hint_label, recordings[playing_index].name);
    if(playing_index >= 0 && playing_index < recording_count &&
       play_icons[playing_index] != NULL) {
        lv_label_set_text(play_icons[playing_index],
                          state == RECORDER_AUDIO_PLAY_PAUSED ?
                          LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    }
}

static void screen_size_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    /* Popup lists use the old geometry; close them without changing selections. */
    if(lv_dropdown_is_open(capture_dropdown)) lv_dropdown_close(capture_dropdown);
    if(lv_dropdown_is_open(playback_dropdown)) lv_dropdown_close(playback_dropdown);
    layout_ui();
}

static void update_waveform(uint8_t peak, bool active)
{
    static uint32_t phase;
    phase++;
    for(int i = 0; i < WAVE_BAR_COUNT; i++) {
        if(wave_bars[i] == NULL) continue;
        uint32_t pattern = (uint32_t)((i * 23 + phase * 7) % 41);
        int32_t height = active ? 8 + (int32_t)((peak * (35 + pattern)) / 75) :
                                  8 + (i % 5) * 3;
        int32_t maximum = landscape_layout ? 78 : 130;
        if(height > maximum) height = maximum;
        lv_obj_set_height(wave_bars[i], height);
        lv_obj_set_style_bg_color(
            wave_bars[i],
            lv_color_hex(active ? (peak > 82 ? COLOR_RED : COLOR_MINT) : COLOR_LINE),
            0);
    }
}

static void audio_timer(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    recorder_audio_state_t state = recorder_audio_get_state(audio);
    uint32_t elapsed = recorder_audio_get_elapsed_ms(audio);
    uint8_t peak = recorder_audio_get_peak(audio);
    bool recording = state == RECORDER_AUDIO_RECORDING;
    char elapsed_text[16];
    format_time(elapsed_text, sizeof(elapsed_text), elapsed);
    lv_label_set_text(timer_label, elapsed_text);
    lv_bar_set_value(level_bar, recording ? peak : 0, LV_ANIM_ON);
    update_waveform(peak, recording);
    update_header(state);

    if(state == RECORDER_AUDIO_IDLE && playing_index >= 0) {
        if(playing_index < recording_count && play_icons[playing_index] != NULL)
            lv_label_set_text(play_icons[playing_index], LV_SYMBOL_PLAY);
        playing_index = -1;
        update_controls(RECORDER_AUDIO_IDLE);
        lv_label_set_text(hint_label, "Playback finished");
    }
    else if(state == RECORDER_AUDIO_ERROR) {
        if(playing_index >= 0 && playing_index < recording_count &&
           play_icons[playing_index] != NULL)
            lv_label_set_text(play_icons[playing_index], LV_SYMBOL_PLAY);
        playing_index = -1;
        char error[192];
        recorder_audio_get_error(audio, error, sizeof(error));
        lv_label_set_text(hint_label, error[0] ? error : "Audio device error");
        update_controls(state);
    }
}

void app_ui_create(void)
{
    init_fonts();
    const char * configured_directory = getenv("RECORDER_LIBRARY_DIR");
    const char * home = getenv("HOME");
    snprintf(recording_directory, sizeof(recording_directory), "%s",
             configured_directory && configured_directory[0] ?
             configured_directory : "");
    if(recording_directory[0] == '\0')
        snprintf(recording_directory, sizeof(recording_directory), "%s/Recordings",
                 home && home[0] ? home : "/home/root");
    ensure_recording_directory();
    scan_recordings();

    const char * capture = getenv("RECORDER_CAPTURE_DEVICE");
    const char * playback = getenv("RECORDER_PLAYBACK_DEVICE");
    scan_audio_devices();
    const char * preferred_capture = capture && capture[0] ? capture :
                                     RECORDER_AUDIO_DEFAULT_DEVICE;
    const char * preferred_playback = playback && playback[0] ? playback :
                                      RECORDER_AUDIO_DEFAULT_DEVICE;
    select_preferred_device(&capture_devices, preferred_capture,
                            "Configured microphone");
    select_preferred_device(&playback_devices, preferred_playback,
                            "Configured output");
    audio = recorder_audio_create(preferred_capture, preferred_playback);
    recorder_audio_set_devices(audio,
        capture_devices.devices[capture_devices.initial],
        playback_devices.devices[playback_devices.initial]);
    uint16_t playback_gain = 200;
    const char * configured_gain = getenv("RECORDER_PLAYBACK_GAIN");
    if(configured_gain != NULL && configured_gain[0] != '\0') {
        long parsed = strtol(configured_gain, NULL, 10);
        if(parsed >= 50 && parsed <= 800) playback_gain = (uint16_t)parsed;
    }
    recorder_audio_set_playback_gain(audio, playback_gain);
    uint8_t capture_gain = 6;
    const char * configured_capture_gain = getenv("RECORDER_CAPTURE_GAIN");
    if(configured_capture_gain != NULL && configured_capture_gain[0] != '\0') {
        long parsed = strtol(configured_capture_gain, NULL, 10);
        if(parsed >= 0 && parsed <= 14) capture_gain = (uint8_t)parsed;
    }
    recorder_audio_set_capture_gain(audio, capture_gain);

    screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_font(screen, &ui_font_14, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    create_layout();
    lv_timer_create(audio_timer, 100, NULL);
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
}
