#include "app_ui.h"
#include "music_alsa.h"

#include <stdbool.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <lvgl/lvgl.h>

#define COLOR_BG          0x101414
#define COLOR_SURFACE     0x171C1B
#define COLOR_SURFACE_ALT 0x202725
#define COLOR_TEXT        0xF4F3EE
#define COLOR_MUTED       0x929C98
#define COLOR_LINE        0x303836
#define COLOR_TEAL        0x5CD6B3
#define COLOR_CORAL       0xF27767
#define COLOR_YELLOW      0xE8BD62
#define COLOR_BLUE        0x6F9FE8
#define COLOR_PINK        0xD982A6

#define MAX_TRACKS 5
#define MUSIC_PATH_MAX 512
#define MAX_AUDIO_OUTPUTS 8

typedef struct {
    char title[64];
    char artist[64];
    char path[MUSIC_PATH_MAX];
    uint16_t duration;
    uint32_t cover_color;
    uint32_t accent_color;
    bool available;
} track_t;

typedef struct {
    char label[64];
    char device[96];
} audio_output_t;

static track_t tracks[MAX_TRACKS];
static int track_count;
static music_alsa_t * audio_player;
static audio_output_t audio_outputs[MAX_AUDIO_OUTPUTS];
static uint8_t audio_output_count;
static uint8_t selected_output;

static int current_track;
static uint16_t elapsed_seconds;
static uint8_t repeat_mode;
static uint8_t volume_value = 72;
static bool is_playing;
static bool shuffle_enabled;
static bool saved_tracks[MAX_TRACKS];

static lv_obj_t * title_label;
static lv_obj_t * artist_label;
static lv_obj_t * position_label;
static lv_obj_t * duration_label;
static lv_obj_t * progress_slider;
static lv_obj_t * play_button;
static lv_obj_t * play_icon;
static lv_obj_t * shuffle_button;
static lv_obj_t * shuffle_icon;
static lv_obj_t * repeat_button;
static lv_obj_t * repeat_icon;
static lv_obj_t * save_button;
static lv_obj_t * save_icon;
static lv_obj_t * volume_icon;
static lv_obj_t * volume_label;
static lv_obj_t * volume_slider;
static lv_obj_t * screen;
static lv_obj_t * header_panel;
static lv_obj_t * brand_mark;
static lv_obj_t * mix_name_label;
static lv_obj_t * header_status;
static lv_obj_t * workspace;
static lv_obj_t * player_panel;
static lv_obj_t * player_details;
static lv_obj_t * queue_panel;
static lv_obj_t * album_art;
static lv_obj_t * album_bar_one;
static lv_obj_t * album_bar_two;
static lv_obj_t * album_disc;
static lv_obj_t * album_disc_ring;
static lv_obj_t * album_center;
static lv_obj_t * queue_rows[MAX_TRACKS];
static lv_obj_t * queue_numbers[MAX_TRACKS];
static lv_obj_t * queue_titles[MAX_TRACKS];
static lv_obj_t * queue_artists[MAX_TRACKS];
static lv_obj_t * queue_durations[MAX_TRACKS];
static lv_obj_t * queue_markers[MAX_TRACKS];
static lv_font_t music_font_14;
static lv_font_t music_font_20;
static bool music_fonts_initialized;

static void update_track(bool reset_position);

static void init_music_fonts(void)
{
    if(music_fonts_initialized) return;

    music_font_14 = lv_font_montserrat_14;
    music_font_14.fallback = &lv_font_source_han_sans_sc_14_cjk;
    music_font_20 = lv_font_montserrat_20;
    music_font_20.fallback = &lv_font_source_han_sans_sc_14_cjk;
    music_fonts_initialized = true;
}

static const char * get_selected_output_device(void)
{
    if(selected_output < audio_output_count) {
        return audio_outputs[selected_output].device;
    }
    return MUSIC_ALSA_DEFAULT_DEVICE;
}

static bool read_alsa_card_id(unsigned card, char * buffer, size_t size)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/asound/card%u/id", card);

    FILE * file = fopen(path, "r");
    if(file == NULL) return false;

    bool success = fgets(buffer, (int)size, file) != NULL;
    fclose(file);
    if(!success) return false;

    buffer[strcspn(buffer, "\r\n")] = '\0';
    return buffer[0] != '\0';
}

static void add_audio_output(const char * label, const char * device)
{
    if(audio_output_count >= MAX_AUDIO_OUTPUTS) return;

    for(uint8_t i = 0; i < audio_output_count; i++) {
        if(strcmp(device, audio_outputs[i].device) == 0) return;
    }

    audio_output_t * output = &audio_outputs[audio_output_count++];
    snprintf(output->label, sizeof(output->label), "%s", label);
    snprintf(output->device, sizeof(output->device), "%s", device);
}

static void load_audio_outputs(const char * configured_device)
{
    audio_output_count = 0;
    selected_output = 0;

    FILE * pcm = fopen("/proc/asound/pcm", "r");
    if(pcm != NULL) {
        char line[256];
        while(fgets(line, sizeof(line), pcm) != NULL &&
              audio_output_count < MAX_AUDIO_OUTPUTS) {
            unsigned card;
            unsigned device;
            char card_id[64];
            char label[64];
            char pcm_name[96];

            if(sscanf(line, "%u-%u:", &card, &device) != 2) continue;
            if(strstr(line, ": playback ") == NULL) continue;
            if(!read_alsa_card_id(card, card_id, sizeof(card_id))) continue;

            snprintf(label, sizeof(label), "%s (%u,%u)", card_id, card, device);
            snprintf(pcm_name, sizeof(pcm_name), "plughw:CARD=%s,DEV=%u",
                     card_id, device);
            add_audio_output(label, pcm_name);
        }
        fclose(pcm);
    }

    if(audio_output_count == 0) {
        add_audio_output("ALSA Default", "default");
    }

    const char * preferred =
        configured_device != NULL && configured_device[0] != '\0'
            ? configured_device
            : MUSIC_ALSA_DEFAULT_DEVICE;
    for(uint8_t i = 0; i < audio_output_count; i++) {
        if(strcmp(preferred, audio_outputs[i].device) == 0) {
            selected_output = i;
            break;
        }
    }
}

static int compare_tracks(const void * left, const void * right)
{
    const track_t * first = left;
    const track_t * second = right;
    return strcasecmp(first->title, second->title);
}

static void scan_music_directory(const char * path, const char * source_name)
{
    DIR * directory = opendir(path);
    if(directory == NULL) return;

    struct dirent * entry;
    while(track_count < MAX_TRACKS && (entry = readdir(directory)) != NULL) {
        const char * extension = strrchr(entry->d_name, '.');
        if(extension == NULL || strcasecmp(extension, ".wav") != 0) continue;

        track_t candidate;
        memset(&candidate, 0, sizeof(candidate));
        int written = snprintf(candidate.path, sizeof(candidate.path), "%s/%s",
                               path, entry->d_name);
        if(written < 0 || (size_t)written >= sizeof(candidate.path)) continue;

        uint32_t duration_ms;
        if(music_alsa_probe_wav(candidate.path, &duration_ms) != 0) continue;

        size_t source_length = (size_t)(extension - entry->d_name);
        size_t title_length = source_length;
        if(title_length >= sizeof(candidate.title)) {
            title_length = sizeof(candidate.title) - 1;
            while(title_length > 0 && title_length < source_length &&
                  ((unsigned char)entry->d_name[title_length] & 0xC0U) == 0x80U) {
                title_length--;
            }
        }
        memcpy(candidate.title, entry->d_name, title_length);
        candidate.title[title_length] = '\0';
        for(size_t i = 0; candidate.title[i] != '\0'; i++) {
            if(candidate.title[i] == '_') candidate.title[i] = ' ';
        }
        snprintf(candidate.artist, sizeof(candidate.artist), "%s", source_name);
        candidate.duration = (uint16_t)((duration_ms + 500) / 1000);
        candidate.available = true;
        tracks[track_count++] = candidate;
    }
    closedir(directory);
}

static void load_music_library(void)
{
    static const uint32_t cover_colors[MAX_TRACKS] = {
        0x183B38, 0x4A2924, 0x263448, 0x493C20, 0x432B38
    };
    static const uint32_t accent_colors[MAX_TRACKS] = {
        COLOR_TEAL, COLOR_CORAL, COLOR_BLUE, COLOR_YELLOW, COLOR_PINK
    };
    char library_path[MUSIC_PATH_MAX];
    const char * configured_path = getenv("MUSIC_LIBRARY_DIR");
    const char * home = getenv("HOME");

    track_count = 0;
    if(configured_path != NULL && configured_path[0] != '\0') {
        scan_music_directory(configured_path, "Local WAV");
    }
    else {
        snprintf(library_path, sizeof(library_path), "%s/Music",
                 home != NULL && home[0] != '\0' ? home : "/home/pi");
        scan_music_directory(library_path, "Local WAV");
    }

    if(track_count == 0) {
        scan_music_directory("/usr/share/app-music/samples", "Original Instrumental");
    }
    if(track_count == 0) scan_music_directory("assets", "Original Instrumental");

    if(track_count == 0) {
        track_count = 1;
        memset(&tracks[0], 0, sizeof(tracks[0]));
        snprintf(tracks[0].title, sizeof(tracks[0].title), "No compatible WAV files");
        snprintf(tracks[0].artist, sizeof(tracks[0].artist),
                 "Add 16-bit PCM files to Music");
    }
    else {
        qsort(tracks, (size_t)track_count, sizeof(tracks[0]), compare_tracks);
    }

    for(int i = 0; i < track_count; i++) {
        tracks[i].cover_color = cover_colors[i];
        tracks[i].accent_color = accent_colors[i];
    }
}

static void set_plain(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static void format_time(char * buffer, size_t size, uint16_t seconds)
{
    snprintf(buffer, size, "%u:%02u", seconds / 60, seconds % 60);
}

static void style_button(lv_obj_t * button, uint32_t background, int32_t radius)
{
    lv_obj_set_style_radius(button, radius, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_LINE), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
}

static lv_obj_t * create_icon_button(lv_obj_t * parent, int32_t size,
                                     const char * symbol, lv_event_cb_t callback,
                                     lv_obj_t ** icon_out)
{
    lv_obj_t * button = lv_button_create(parent);
    lv_obj_set_size(button, size, size);
    lv_obj_set_flex_grow(button, 0);
    style_button(button, COLOR_SURFACE_ALT, LV_RADIUS_CIRCLE);
    if(callback != NULL) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    lv_obj_t * icon = lv_label_create(button);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(icon);
    if(icon_out != NULL) *icon_out = icon;
    return button;
}

static void update_progress_text(uint16_t seconds)
{
    char text[12];
    format_time(text, sizeof(text), seconds);
    lv_label_set_text(position_label, text);
}

static void update_play_button(void)
{
    lv_label_set_text(play_icon, is_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_set_style_bg_color(play_button,
                              lv_color_hex(tracks[current_track].available
                                               ? tracks[current_track].accent_color
                                               : COLOR_LINE), 0);
    lv_obj_set_style_text_color(play_icon,
                                lv_color_hex(tracks[current_track].available
                                                 ? COLOR_BG
                                                 : COLOR_MUTED), 0);
}

static void update_save_button(void)
{
    bool saved = saved_tracks[current_track];
    lv_label_set_text(save_icon, saved ? LV_SYMBOL_OK : LV_SYMBOL_PLUS);
    lv_obj_set_style_bg_color(save_button,
                              lv_color_hex(saved ? tracks[current_track].accent_color
                                                 : COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_text_color(save_icon,
                                lv_color_hex(saved ? COLOR_BG : COLOR_TEXT), 0);
}

static void update_mode_buttons(void)
{
    lv_obj_set_style_bg_color(shuffle_button,
                              lv_color_hex(shuffle_enabled ? COLOR_TEAL : COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_text_color(shuffle_icon,
                                lv_color_hex(shuffle_enabled ? COLOR_BG : COLOR_MUTED), 0);

    lv_label_set_text(repeat_icon, repeat_mode == 2 ? LV_SYMBOL_LOOP " 1" : LV_SYMBOL_LOOP);
    lv_obj_set_style_bg_color(repeat_button,
                              lv_color_hex(repeat_mode ? COLOR_CORAL : COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_text_color(repeat_icon,
                                lv_color_hex(repeat_mode ? COLOR_BG : COLOR_MUTED), 0);
}

static void update_queue(void)
{
    for(int i = 0; i < track_count; i++) {
        bool active = i == current_track;
        lv_obj_set_style_bg_color(queue_rows[i],
                                  lv_color_hex(active ? COLOR_SURFACE_ALT : COLOR_SURFACE), 0);
        lv_obj_set_style_bg_opa(queue_rows[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(queue_numbers[i],
                                    lv_color_hex(active ? tracks[i].accent_color : COLOR_MUTED), 0);
        lv_obj_set_style_text_color(queue_titles[i],
                                    lv_color_hex(active ? COLOR_TEXT : 0xC4CAC7), 0);
        lv_obj_set_style_text_color(queue_artists[i], lv_color_hex(COLOR_MUTED), 0);
        lv_obj_set_style_text_color(queue_durations[i], lv_color_hex(COLOR_MUTED), 0);
        lv_obj_set_style_bg_color(queue_markers[i],
                                  lv_color_hex(tracks[i].accent_color), 0);
        lv_obj_set_style_bg_opa(queue_markers[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void update_album(void)
{
    const track_t * track = &tracks[current_track];
    lv_obj_set_style_bg_color(album_art, lv_color_hex(track->cover_color), 0);
    lv_obj_set_style_bg_color(album_bar_one, lv_color_hex(track->accent_color), 0);
    lv_obj_set_style_bg_color(album_bar_two, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_bg_color(album_disc, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_color(album_disc, lv_color_hex(track->accent_color), 0);
    lv_obj_set_style_border_color(album_disc_ring, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_style_bg_color(album_center, lv_color_hex(track->accent_color), 0);
}

static void update_track(bool reset_position)
{
    const track_t * track = &tracks[current_track];
    char duration[12];

    if(reset_position) elapsed_seconds = 0;
    lv_label_set_text(title_label, track->title);
    lv_label_set_text(artist_label, track->artist);
    if(track->available) format_time(duration, sizeof(duration), track->duration);
    else snprintf(duration, sizeof(duration), "--:--");
    lv_label_set_text(duration_label, duration);
    lv_slider_set_range(progress_slider, 0, track->duration > 0 ? track->duration : 1);
    lv_slider_set_value(progress_slider, elapsed_seconds, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(progress_slider,
                              lv_color_hex(track->accent_color), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(progress_slider,
                              lv_color_hex(track->accent_color), LV_PART_KNOB);
    update_progress_text(elapsed_seconds);
    update_album();
    update_play_button();
    update_save_button();
    update_queue();
}

static void select_track(int index)
{
    if(index < 0) index = track_count - 1;
    if(index >= track_count) index = 0;
    current_track = index;
    is_playing = false;
    update_track(true);

    if(tracks[current_track].available && audio_player != NULL) {
        music_alsa_set_volume(audio_player, volume_value);
        is_playing = music_alsa_play_file(audio_player, tracks[current_track].path) == 0;
        if(!is_playing) {
            char error[96];
            music_alsa_get_error(audio_player, error, sizeof(error));
            lv_label_set_text(artist_label, error[0] ? error : "ALSA playback failed");
        }
        update_play_button();
    }
}

static int adjacent_track_index(int direction)
{
    static const uint8_t shuffle_order[MAX_TRACKS] = {0, 3, 1, 4, 2};

    if(!shuffle_enabled) return current_track + direction;

    uint8_t active_order[MAX_TRACKS];
    int active_count = 0;
    for(int i = 0; i < MAX_TRACKS; i++) {
        if(shuffle_order[i] < track_count) active_order[active_count++] = shuffle_order[i];
    }
    for(int i = 0; i < active_count; i++) {
        if(active_order[i] != current_track) continue;
        int next_position = (i + direction + active_count) % active_count;
        return active_order[next_position];
    }
    return current_track + direction;
}

static void play_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(!tracks[current_track].available || audio_player == NULL) return;

    music_alsa_state_t state = music_alsa_get_state(audio_player);
    if(state == MUSIC_ALSA_PLAYING) {
        music_alsa_set_paused(audio_player, true);
        is_playing = false;
    }
    else if(state == MUSIC_ALSA_PAUSED) {
        music_alsa_set_paused(audio_player, false);
        is_playing = true;
    }
    else {
        is_playing = music_alsa_play_file(audio_player, tracks[current_track].path) == 0;
        music_alsa_set_volume(audio_player, volume_value);
        if(!is_playing) {
            char error[96];
            music_alsa_get_error(audio_player, error, sizeof(error));
            lv_label_set_text(artist_label, error[0] ? error : "ALSA playback failed");
        }
    }
    update_play_button();
}

static void previous_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(elapsed_seconds > 5) {
        elapsed_seconds = 0;
        lv_slider_set_value(progress_slider, 0, LV_ANIM_OFF);
        update_progress_text(0);
        if(audio_player != NULL) music_alsa_seek_ms(audio_player, 0);
        return;
    }
    select_track(adjacent_track_index(-1));
}

static void next_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    select_track(adjacent_track_index(1));
}

static void shuffle_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    shuffle_enabled = !shuffle_enabled;
    update_mode_buttons();
}

static void repeat_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    repeat_mode = (repeat_mode + 1) % 3;
    update_mode_buttons();
}

static void save_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(!tracks[current_track].available) return;
    saved_tracks[current_track] = !saved_tracks[current_track];
    update_save_button();
}

static void progress_changed(lv_event_t * event)
{
    lv_obj_t * slider = lv_event_get_target_obj(event);
    elapsed_seconds = (uint16_t)lv_slider_get_value(slider);
    update_progress_text(elapsed_seconds);
    if(audio_player != NULL && tracks[current_track].available) {
        music_alsa_seek_ms(audio_player, (uint32_t)elapsed_seconds * 1000);
    }
}

static void volume_changed(lv_event_t * event)
{
    lv_obj_t * slider = lv_event_get_target_obj(event);
    volume_value = (uint8_t)lv_slider_get_value(slider);

    if(volume_value == 0) lv_label_set_text(volume_icon, LV_SYMBOL_MUTE);
    else if(volume_value < 65) lv_label_set_text(volume_icon, LV_SYMBOL_VOLUME_MID);
    else lv_label_set_text(volume_icon, LV_SYMBOL_VOLUME_MAX);
    lv_label_set_text_fmt(volume_label, "%u", volume_value);
    if(audio_player != NULL) music_alsa_set_volume(audio_player, volume_value);
}

static void output_changed(lv_event_t * event)
{
    lv_obj_t * dropdown = lv_event_get_target_obj(event);
    uint32_t output = lv_dropdown_get_selected(dropdown);
    if(output >= audio_output_count || output == selected_output) return;

    selected_output = (uint8_t)output;
    if(audio_player != NULL) music_alsa_destroy(audio_player);
    audio_player = music_alsa_create(get_selected_output_device());
    if(audio_player != NULL) music_alsa_set_volume(audio_player, volume_value);

    is_playing = false;
    update_track(true);
}

static void queue_item_clicked(lv_event_t * event)
{
    intptr_t index = (intptr_t)lv_event_get_user_data(event);
    select_track((int)index);
}

static void playback_timer(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    if(audio_player == NULL || !tracks[current_track].available) return;

    music_alsa_state_t state = music_alsa_get_state(audio_player);
    if(state == MUSIC_ALSA_PLAYING || state == MUSIC_ALSA_PAUSED) {
        uint32_t position_ms = music_alsa_get_position_ms(audio_player);
        uint32_t duration_ms = music_alsa_get_duration_ms(audio_player);
        elapsed_seconds = (uint16_t)(position_ms / 1000);
        if(duration_ms > 0) {
            uint16_t duration_seconds = (uint16_t)((duration_ms + 500) / 1000);
            if(duration_seconds != tracks[current_track].duration) {
                tracks[current_track].duration = duration_seconds;
                lv_slider_set_range(progress_slider, 0, duration_seconds);
                char duration[12];
                format_time(duration, sizeof(duration), duration_seconds);
                lv_label_set_text(duration_label, duration);
            }
        }
        lv_slider_set_value(progress_slider, elapsed_seconds, LV_ANIM_OFF);
        update_progress_text(elapsed_seconds);
        bool playing_now = state == MUSIC_ALSA_PLAYING;
        if(playing_now != is_playing) {
            is_playing = playing_now;
            update_play_button();
        }
        return;
    }

    if(state == MUSIC_ALSA_ERROR) {
        char error[96];
        music_alsa_get_error(audio_player, error, sizeof(error));
        is_playing = false;
        update_play_button();
        lv_label_set_text(artist_label, error[0] ? error : "ALSA playback failed");
        return;
    }

    if(!is_playing) return;

    if(repeat_mode == 2) {
        select_track(current_track);
    }
    else if(current_track == track_count - 1 && repeat_mode == 0) {
        elapsed_seconds = tracks[current_track].duration;
        lv_slider_set_value(progress_slider, elapsed_seconds, LV_ANIM_OFF);
        update_progress_text(elapsed_seconds);
        is_playing = false;
        update_play_button();
    }
    else {
        select_track(adjacent_track_index(1));
    }
}

static lv_obj_t * create_album_art(lv_obj_t * parent, int32_t size)
{
    album_art = lv_obj_create(parent);
    lv_obj_set_size(album_art, size, size);
    lv_obj_set_flex_grow(album_art, 0);
    lv_obj_set_style_radius(album_art, 6, 0);
    lv_obj_set_style_border_width(album_art, 1, 0);
    lv_obj_set_style_border_color(album_art, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_all(album_art, 0, 0);
    lv_obj_set_style_shadow_width(album_art, 0, 0);
    lv_obj_set_scrollable(album_art, false);

    album_bar_one = lv_obj_create(album_art);
    lv_obj_set_size(album_bar_one, lv_pct(48), lv_pct(12));
    lv_obj_align(album_bar_one, LV_ALIGN_TOP_LEFT, 22, 24);
    lv_obj_set_style_radius(album_bar_one, 0, 0);
    lv_obj_set_style_border_width(album_bar_one, 0, 0);
    lv_obj_set_style_pad_all(album_bar_one, 0, 0);

    album_bar_two = lv_obj_create(album_art);
    lv_obj_set_size(album_bar_two, lv_pct(26), lv_pct(6));
    lv_obj_align(album_bar_two, LV_ALIGN_BOTTOM_RIGHT, -24, -26);
    lv_obj_set_style_radius(album_bar_two, 0, 0);
    lv_obj_set_style_border_width(album_bar_two, 0, 0);
    lv_obj_set_style_pad_all(album_bar_two, 0, 0);

    album_disc = lv_obj_create(album_art);
    lv_obj_set_size(album_disc, lv_pct(66), lv_pct(66));
    lv_obj_center(album_disc);
    lv_obj_set_style_radius(album_disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(album_disc, 3, 0);
    lv_obj_set_style_pad_all(album_disc, 0, 0);
    lv_obj_set_scrollable(album_disc, false);

    album_disc_ring = lv_obj_create(album_disc);
    lv_obj_set_size(album_disc_ring, lv_pct(62), lv_pct(62));
    lv_obj_center(album_disc_ring);
    lv_obj_set_style_radius(album_disc_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(album_disc_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(album_disc_ring, 1, 0);
    lv_obj_set_style_border_opa(album_disc_ring, LV_OPA_40, 0);
    lv_obj_set_style_pad_all(album_disc_ring, 0, 0);

    album_center = lv_obj_create(album_disc);
    lv_obj_set_size(album_center, lv_pct(18), lv_pct(18));
    lv_obj_center(album_center);
    lv_obj_set_style_radius(album_center, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(album_center, 0, 0);
    lv_obj_set_style_pad_all(album_center, 0, 0);

    lv_obj_t * spindle = lv_obj_create(album_center);
    lv_obj_set_size(spindle, lv_pct(24), lv_pct(24));
    lv_obj_center(spindle);
    lv_obj_set_style_radius(spindle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(spindle, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_width(spindle, 0, 0);
    lv_obj_set_style_pad_all(spindle, 0, 0);

    return album_art;
}

static lv_obj_t * create_metadata(lv_obj_t * parent)
{
    lv_obj_t * row = lv_obj_create(parent);
    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 68);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t * text = lv_obj_create(row);
    set_plain(text);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, 5, 0);

    title_label = lv_label_create(text);
    lv_obj_set_width(title_label, lv_pct(100));
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(title_label, &music_font_20, 0);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_TEXT), 0);

    artist_label = lv_label_create(text);
    lv_obj_set_width(artist_label, lv_pct(100));
    lv_label_set_long_mode(artist_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(artist_label, lv_color_hex(COLOR_MUTED), 0);

    save_button = create_icon_button(row, 44, LV_SYMBOL_PLUS, save_clicked, &save_icon);
    return row;
}

static lv_obj_t * create_progress(lv_obj_t * parent)
{
    lv_obj_t * group = lv_obj_create(parent);
    set_plain(group);
    lv_obj_set_size(group, lv_pct(100), 56);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(group, 8, 0);

    progress_slider = lv_slider_create(group);
    lv_obj_set_size(progress_slider, lv_pct(100), 20);
    lv_slider_set_range(progress_slider, 0,
                        tracks[0].duration > 0 ? tracks[0].duration : 1);
    lv_obj_set_style_bg_color(progress_slider, lv_color_hex(COLOR_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(progress_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(progress_slider, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress_slider, lv_color_hex(COLOR_TEAL), LV_PART_INDICATOR);
    lv_obj_set_style_radius(progress_slider, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(progress_slider, lv_color_hex(COLOR_TEAL), LV_PART_KNOB);
    lv_obj_set_style_width(progress_slider, 16, LV_PART_KNOB);
    lv_obj_set_style_height(progress_slider, 16, LV_PART_KNOB);
    lv_obj_add_event_cb(progress_slider, progress_changed, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * times = lv_obj_create(group);
    set_plain(times);
    lv_obj_set_size(times, lv_pct(100), 18);
    lv_obj_set_flex_flow(times, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(times, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    position_label = lv_label_create(times);
    lv_obj_set_style_text_color(position_label, lv_color_hex(COLOR_MUTED), 0);
    duration_label = lv_label_create(times);
    lv_obj_set_style_text_color(duration_label, lv_color_hex(COLOR_MUTED), 0);
    return group;
}

static lv_obj_t * create_transport(lv_obj_t * parent)
{
    lv_obj_t * controls = lv_obj_create(parent);
    set_plain(controls);
    lv_obj_set_size(controls, lv_pct(100), 76);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    shuffle_button = create_icon_button(controls, 44, LV_SYMBOL_SHUFFLE,
                                        shuffle_clicked, &shuffle_icon);
    lv_obj_t * previous = create_icon_button(controls, 50, LV_SYMBOL_PREV,
                                             previous_clicked, NULL);
    play_button = create_icon_button(controls, 68, LV_SYMBOL_PAUSE,
                                     play_clicked, &play_icon);
    lv_obj_t * next = create_icon_button(controls, 50, LV_SYMBOL_NEXT,
                                         next_clicked, NULL);
    repeat_button = create_icon_button(controls, 44, LV_SYMBOL_LOOP,
                                       repeat_clicked, &repeat_icon);
    LV_UNUSED(previous);
    LV_UNUSED(next);
    update_mode_buttons();
    return controls;
}

static lv_obj_t * create_volume(lv_obj_t * parent)
{
    lv_obj_t * row = lv_obj_create(parent);
    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 38);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 12, 0);

    volume_icon = lv_label_create(row);
    lv_label_set_text(volume_icon, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_width(volume_icon, 24);
    lv_obj_set_style_text_color(volume_icon, lv_color_hex(COLOR_MUTED), 0);

    volume_slider = lv_slider_create(row);
    lv_obj_set_height(volume_slider, 18);
    lv_obj_set_flex_grow(volume_slider, 1);
    lv_slider_set_range(volume_slider, 0, 100);
    lv_slider_set_value(volume_slider, volume_value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_TEXT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_TEXT), LV_PART_KNOB);
    lv_obj_set_style_width(volume_slider, 12, LV_PART_KNOB);
    lv_obj_set_style_height(volume_slider, 12, LV_PART_KNOB);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_VALUE_CHANGED, NULL);

    volume_label = lv_label_create(row);
    lv_obj_set_width(volume_label, 30);
    lv_obj_set_style_text_align(volume_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(volume_label, lv_color_hex(COLOR_MUTED), 0);
    lv_label_set_text_fmt(volume_label, "%u", volume_value);
    return row;
}

static lv_obj_t * create_player(lv_obj_t * parent, bool portrait)
{
    lv_obj_t * player = lv_obj_create(parent);
    player_panel = player;
    set_plain(player);
    if(portrait) {
        lv_obj_set_size(player, lv_pct(100), 680);
        lv_obj_set_flex_flow(player, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(player, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(player, 12, 0);
        create_album_art(player, 336);
    }
    else {
        lv_obj_set_height(player, lv_pct(100));
        lv_obj_set_flex_grow(player, 3);
        lv_obj_set_flex_flow(player, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(player, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(player, 24, 0);
        create_album_art(player, 300);
    }

    lv_obj_t * details = lv_obj_create(player);
    player_details = details;
    set_plain(details);
    if(portrait) lv_obj_set_size(details, lv_pct(100), 330);
    else {
        lv_obj_set_height(details, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(details, 1);
    }
    lv_obj_set_flex_flow(details, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(details, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(details, portrait ? 7 : 10, 0);

    create_metadata(details);
    create_progress(details);
    create_transport(details);
    create_volume(details);
    return player;
}

static lv_obj_t * create_queue(lv_obj_t * parent, bool portrait)
{
    lv_obj_t * queue = lv_obj_create(parent);
    queue_panel = queue;
    lv_obj_set_style_bg_color(queue, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(queue, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(queue, 1, 0);
    lv_obj_set_style_border_color(queue, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_radius(queue, 6, 0);
    lv_obj_set_style_shadow_width(queue, 0, 0);
    lv_obj_set_style_pad_all(queue, portrait ? 12 : 16, 0);
    lv_obj_set_style_pad_row(queue, 4, 0);
    lv_obj_set_flex_flow(queue, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(queue, false);
    if(portrait) {
        lv_obj_set_width(queue, lv_pct(100));
        lv_obj_set_height(queue, 0);
        lv_obj_set_flex_grow(queue, 1);
    }
    else {
        lv_obj_set_height(queue, lv_pct(100));
        lv_obj_set_flex_grow(queue, 2);
    }

    lv_obj_t * heading = lv_obj_create(queue);
    set_plain(heading);
    lv_obj_set_size(heading, lv_pct(100), 34);
    lv_obj_set_flex_flow(heading, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(heading, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t * heading_label = lv_label_create(heading);
    lv_label_set_text(heading_label, LV_SYMBOL_LIST "  UP NEXT");
    lv_obj_set_style_text_color(heading_label, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * count = lv_label_create(heading);
    if(tracks[0].available) {
        lv_label_set_text_fmt(count, "%d WAV%s", track_count, track_count == 1 ? "" : "S");
    }
    else {
        lv_label_set_text(count, "NO WAV");
    }
    lv_obj_set_style_text_color(count, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * list = lv_obj_create(queue);
    set_plain(list);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_height(list, 0);
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_scrollable(list, true);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);

    for(int i = 0; i < track_count; i++) {
        char number[4];
        char duration[12];
        snprintf(number, sizeof(number), "%02d", i + 1);
        format_time(duration, sizeof(duration), tracks[i].duration);

        queue_rows[i] = lv_button_create(list);
        lv_obj_set_size(queue_rows[i], lv_pct(100), portrait ? 54 : 62);
        lv_obj_set_flex_grow(queue_rows[i], 0);
        style_button(queue_rows[i], COLOR_SURFACE, 4);
        lv_obj_set_style_bg_opa(queue_rows[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_hor(queue_rows[i], 10, 0);
        lv_obj_set_style_pad_ver(queue_rows[i], 6, 0);
        lv_obj_set_style_pad_column(queue_rows[i], 10, 0);
        lv_obj_set_flex_flow(queue_rows[i], LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(queue_rows[i], LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(queue_rows[i], queue_item_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);

        queue_markers[i] = lv_obj_create(queue_rows[i]);
        lv_obj_set_size(queue_markers[i], 3, portrait ? 30 : 38);
        lv_obj_set_style_radius(queue_markers[i], 2, 0);
        lv_obj_set_style_border_width(queue_markers[i], 0, 0);
        lv_obj_set_style_pad_all(queue_markers[i], 0, 0);

        queue_numbers[i] = lv_label_create(queue_rows[i]);
        lv_obj_set_width(queue_numbers[i], 25);
        lv_label_set_text(queue_numbers[i], number);

        lv_obj_t * text = lv_obj_create(queue_rows[i]);
        set_plain(text);
        lv_obj_set_height(text, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(text, 1);
        lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(text, 2, 0);

        queue_titles[i] = lv_label_create(text);
        lv_obj_set_width(queue_titles[i], lv_pct(100));
        lv_label_set_long_mode(queue_titles[i], LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(queue_titles[i], tracks[i].title);

        queue_artists[i] = lv_label_create(text);
        lv_obj_set_width(queue_artists[i], lv_pct(100));
        lv_label_set_long_mode(queue_artists[i], LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(queue_artists[i], tracks[i].artist);
        lv_obj_set_style_text_font(queue_artists[i], &lv_font_montserrat_12, 0);

        queue_durations[i] = lv_label_create(queue_rows[i]);
        lv_obj_set_width(queue_durations[i], 42);
        lv_obj_set_style_text_align(queue_durations[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_text(queue_durations[i], duration);
    }

    return queue;
}

static void create_header(lv_obj_t * screen, bool portrait)
{
    lv_obj_t * header = lv_obj_create(screen);
    header_panel = header;
    lv_obj_set_size(header, lv_pct(100), portrait ? 70 : 56);
    lv_obj_set_flex_grow(header, 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_hor(header, portrait ? 20 : 24, 0);
    lv_obj_set_style_pad_ver(header, 8, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t * brand = lv_obj_create(header);
    set_plain(brand);
    lv_obj_set_height(brand, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(brand, 1);
    lv_obj_set_flex_flow(brand, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brand, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(brand, 12, 0);

    lv_obj_t * mark = lv_obj_create(brand);
    brand_mark = mark;
    lv_obj_set_size(mark, portrait ? 42 : 36, portrait ? 42 : 36);
    lv_obj_set_style_radius(mark, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(mark, lv_color_hex(COLOR_CORAL), 0);
    lv_obj_set_style_border_width(mark, 0, 0);
    lv_obj_set_style_pad_all(mark, 0, 0);

    lv_obj_t * note = lv_label_create(mark);
    lv_label_set_text(note, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(note, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(COLOR_BG), 0);
    lv_obj_center(note);

    lv_obj_t * brand_text = lv_obj_create(brand);
    set_plain(brand_text);
    lv_obj_set_height(brand_text, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(brand_text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(brand_text, 1, 0);

    lv_obj_t * app_name = lv_label_create(brand_text);
    lv_label_set_text(app_name, "MUSIC");
    lv_obj_set_style_text_font(app_name, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(app_name, lv_color_hex(COLOR_TEXT), 0);

    mix_name_label = lv_label_create(brand_text);
    lv_label_set_text(mix_name_label, "LOCAL WAV LIBRARY");
    lv_obj_set_style_text_font(mix_name_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(mix_name_label, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_hidden(mix_name_label, !portrait);

    lv_obj_t * output_group = lv_obj_create(header);
    set_plain(output_group);
    lv_obj_set_size(output_group, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(output_group, 0);
    lv_obj_set_flex_flow(output_group, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(output_group, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(output_group, 10, 0);

    lv_obj_t * output_label = lv_label_create(output_group);
    lv_label_set_text(output_label, "OUTPUT");
    lv_obj_set_style_text_font(output_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(output_label, lv_color_hex(COLOR_MUTED), 0);

    header_status = lv_dropdown_create(output_group);
    lv_obj_set_size(header_status, portrait ? 152 : 176, 34);
    lv_dropdown_set_options(header_status, audio_outputs[0].label);
    for(uint8_t i = 1; i < audio_output_count; i++) {
        lv_dropdown_add_option(header_status, audio_outputs[i].label,
                               LV_DROPDOWN_POS_LAST);
    }
    lv_dropdown_set_selected(header_status, selected_output);
    lv_dropdown_set_symbol(header_status, LV_SYMBOL_DOWN);
    lv_obj_set_style_radius(header_status, 4, 0);
    lv_obj_set_style_bg_color(header_status, lv_color_hex(COLOR_SURFACE_ALT), 0);
    lv_obj_set_style_bg_opa(header_status, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header_status, 0, 0);
    lv_obj_set_style_pad_hor(header_status, 10, 0);
    lv_obj_set_style_text_font(header_status, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(header_status, lv_color_hex(COLOR_TEAL), 0);
    lv_obj_add_event_cb(header_status, output_changed, LV_EVENT_VALUE_CHANGED, NULL);
}

static void layout_ui(void)
{
    int32_t width = lv_display_get_horizontal_resolution(NULL);
    int32_t height = lv_display_get_vertical_resolution(NULL);
    bool portrait = height >= width;

    lv_obj_set_height(header_panel, portrait ? 70 : 56);
    lv_obj_set_style_pad_hor(header_panel, portrait ? 20 : 24, 0);
    lv_obj_set_size(brand_mark, portrait ? 42 : 36, portrait ? 42 : 36);
    lv_obj_set_hidden(mix_name_label, !portrait);
    lv_obj_set_size(header_status, portrait ? 152 : 176, 34);

    lv_obj_set_style_pad_all(workspace, portrait ? 18 : 20, 0);
    lv_obj_set_style_pad_row(workspace, portrait ? 14 : 0, 0);
    lv_obj_set_style_pad_column(workspace, portrait ? 0 : 20, 0);
    lv_obj_set_flex_flow(workspace, portrait ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);

    if(portrait) {
        lv_obj_set_size(player_panel, lv_pct(100), 680);
        lv_obj_set_flex_grow(player_panel, 0);
        lv_obj_set_flex_flow(player_panel, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(player_panel, 12, 0);
        lv_obj_set_style_pad_column(player_panel, 0, 0);
        lv_obj_set_size(album_art, 336, 336);
        lv_obj_set_size(player_details, lv_pct(100), 330);
        lv_obj_set_flex_grow(player_details, 0);

        lv_obj_set_width(queue_panel, lv_pct(100));
        lv_obj_set_height(queue_panel, 0);
        lv_obj_set_flex_grow(queue_panel, 1);
        lv_obj_set_style_pad_all(queue_panel, 12, 0);
    }
    else {
        lv_obj_set_width(player_panel, 0);
        lv_obj_set_height(player_panel, lv_pct(100));
        lv_obj_set_flex_grow(player_panel, 3);
        lv_obj_set_flex_flow(player_panel, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_row(player_panel, 0, 0);
        lv_obj_set_style_pad_column(player_panel, 24, 0);
        lv_obj_set_size(album_art, 300, 300);
        lv_obj_set_width(player_details, 0);
        lv_obj_set_height(player_details, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(player_details, 1);

        lv_obj_set_width(queue_panel, 0);
        lv_obj_set_height(queue_panel, lv_pct(100));
        lv_obj_set_flex_grow(queue_panel, 2);
        lv_obj_set_style_pad_all(queue_panel, 16, 0);
    }

    for(int i = 0; i < track_count; i++) {
        lv_obj_set_height(queue_rows[i], portrait ? 54 : 62);
        lv_obj_set_height(queue_markers[i], portrait ? 30 : 38);
    }

    lv_obj_invalidate(screen);
}

static void screen_size_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    /* ROTATION_PATCH: Apply the new layout before the current refresh draws it. */
    layout_ui();
}

void app_ui_create(void)
{
    const char * alsa_device = getenv("MUSIC_ALSA_DEVICE");
    init_music_fonts();
    load_music_library();
    load_audio_outputs(alsa_device);
    if(audio_player != NULL) music_alsa_destroy(audio_player);
    audio_player = music_alsa_create(get_selected_output_device());
    if(audio_player != NULL) music_alsa_set_volume(audio_player, volume_value);

    screen = lv_screen_active();
    int32_t width = lv_display_get_horizontal_resolution(NULL);
    int32_t height = lv_display_get_vertical_resolution(NULL);
    bool portrait = height >= width;

    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(screen, &music_font_14, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    create_header(screen, portrait);

    workspace = lv_obj_create(screen);
    set_plain(workspace);
    lv_obj_set_width(workspace, lv_pct(100));
    lv_obj_set_height(workspace, 0);
    lv_obj_set_flex_grow(workspace, 1);
    lv_obj_set_style_pad_all(workspace, portrait ? 18 : 20, 0);
    if(portrait) {
        lv_obj_set_flex_flow(workspace, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(workspace, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(workspace, 14, 0);
    }
    else {
        lv_obj_set_flex_flow(workspace, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(workspace, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(workspace, 20, 0);
    }

    create_player(workspace, portrait);
    create_queue(workspace, portrait);
    layout_ui();
    update_track(true);
    lv_timer_create(playback_timer, 1000, NULL);
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
}
