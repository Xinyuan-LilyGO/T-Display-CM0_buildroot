#ifndef MESHTASTIC_MESH_BACKEND_H
#define MESHTASTIC_MESH_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MESH_TEXT_MAX 220
#define MESH_RX_TEXT_MAX 233
#define MESH_NODES_MAX 48
#define MESH_MESSAGES_MAX 500
#define MESH_CHANNELS_MAX 8
#define MESH_KEY_EXCHANGES_MAX 8
#define MESH_BROADCAST_NODE 0xffffffffu

/* The fields below are kept small and plain so the LVGL UI can consume a
 * snapshot without knowing anything about the protobuf transport. */
typedef struct {
    char host[64];
    unsigned port;
    /* Meshtastic Config.LoRaConfig values. Region uses the official enum
     * values (US=1, EU_433=2, EU_868=3, CN=4, ...). */
    unsigned region;
    unsigned modem_preset;
    unsigned slot; /* LoRa channel_num, zero means automatic. */
    float frequency_offset; /* MHz; crystal calibration correction. */
    float override_frequency; /* MHz; zero means use region/channel calculation. */
    unsigned hops;
    int power;
    bool tx_enabled;
    unsigned role; /* Config.DeviceConfig.Role. */
    char name[40], short_name[5], channel[12], key[65];
} mesh_config_t;

typedef struct {
    uint32_t id, last_heard;
    char name[40], short_name[5];
    float rssi, snr, voltage;
    int battery;
    int32_t latitude, longitude;
    unsigned role, channel, hops_away;
    bool position, has_hops, via_mqtt;
    bool has_rssi, has_snr;
    bool has_public_key, is_licensed;
    uint8_t public_key[32]; /* Only authoritative FromRadio.node_info establishes key readiness. */
} mesh_node_t;

typedef enum { MESH_RECEIVED, MESH_QUEUED, MESH_SENT, MESH_FAILED, MESH_UNCONFIRMED, MESH_ACKNOWLEDGED,
               MESH_WAITING_KEY, MESH_NOT_SENT } mesh_delivery_t;

typedef enum { MESH_KEY_CHECKING, MESH_KEY_WAITING, MESH_KEY_READY, MESH_KEY_TIMEOUT } mesh_key_status_t;
typedef struct { uint32_t peer; mesh_key_status_t status; } mesh_key_exchange_t;

typedef struct {
    uint32_t id, from, to, timestamp, sequence;
    unsigned channel;
    mesh_delivery_t delivery;
    uint32_t routing_error; /* Routing.Error, zero when no routing failure was received. */
    bool read; /* Local read state; independent of a peer's radio ACK. */
    char text[MESH_RX_TEXT_MAX + 1];
} mesh_message_t;

/* A direct conversation is keyed by the other node, independent of channel. */
static inline uint32_t mesh_message_peer(const mesh_message_t * message) {
    if(message->to == MESH_BROADCAST_NODE) return MESH_BROADCAST_NODE;
    return message->delivery == MESH_RECEIVED ? message->from : message->to;
}

typedef struct {
    bool enabled;
    char name[12];
} mesh_channel_t;

typedef enum {
    MESH_CONFIG_IDLE, MESH_CONFIG_SAVING, MESH_CONFIG_VERIFYING,
    MESH_CONFIG_VERIFIED, MESH_CONFIG_MISMATCH, MESH_CONFIG_UNCONFIRMED, MESH_CONFIG_ADJUSTED
} mesh_config_status_t;

typedef struct {
    /* Set after the matching want_config response has supplied the radio
     * config, primary channel and config_complete_id. */
    bool active, busy, error, config_ready;
    bool cache_error;
    bool history_error;
    char history_detail[160];
    uint32_t history_generation; /* Changes when selecting another daemon's history. */
    uint64_t history_revision, history_saved_revision; /* Local disk-write progress, within this generation. */
    /* Both owner names still match known defaults; UI may suggest NodeNum suffixes. */
    bool identity_default;
    mesh_config_status_t config_status;
    char config_detail[192]; /* Last Apply readback result; not overwritten by daemon log messages. */
    uint32_t config_revision;
    uint32_t self, revision, tx, rx, ignored;
    uint32_t message_sequence;
    unsigned primary_channel;
    mesh_channel_t channels[MESH_CHANNELS_MAX];
    float frequency;
    char message[192];
    /* Transport/sync diagnostics are kept separate from daemon log records. */
    char connection_detail[192], last_connection_error[192];
    uint32_t connect_ms, sync_ms;
    size_t node_count, message_count;
    mesh_node_t nodes[MESH_NODES_MAX];
    mesh_message_t messages[MESH_MESSAGES_MAX];
    size_t key_exchange_count;
    mesh_key_exchange_t key_exchanges[MESH_KEY_EXCHANGES_MAX];
} mesh_snapshot_t;

typedef struct mesh_backend mesh_backend_t;

void mesh_config_defaults(mesh_config_t * config);
bool mesh_config_validate(const mesh_config_t * config, char * error, size_t capacity);
mesh_backend_t * mesh_backend_create(void);
void mesh_backend_destroy(mesh_backend_t * backend);
void mesh_backend_config(mesh_backend_t * backend, mesh_config_t * config);
bool mesh_backend_start(mesh_backend_t * backend, const mesh_config_t * config);
/* Apply LoRa, owner and primary-channel settings through meshtasticd's
 * AdminMessage API. The daemon must already be connected. */
bool mesh_backend_apply_config(mesh_backend_t * backend, const mesh_config_t * config);
void mesh_backend_stop(mesh_backend_t * backend);
bool mesh_backend_send(mesh_backend_t * backend, const char * text);
/* destination is a Meshtastic node number; MESH_BROADCAST_NODE sends to all nodes. */
bool mesh_backend_send_to(mesh_backend_t * backend, const char * text, uint32_t destination);
/* Broadcast on an enabled channel, or direct-message a node on that channel. */
bool mesh_backend_send_on_channel(mesh_backend_t * backend, const char * text, uint32_t destination, unsigned channel);
bool mesh_backend_announce(mesh_backend_t * backend);
void mesh_backend_snapshot(mesh_backend_t * backend, mesh_snapshot_t * snapshot);
void mesh_backend_mark_read(mesh_backend_t * backend, uint32_t peer, unsigned channel, uint32_t through_sequence);
/* Clear local history for one conversation, only through the confirmation's
 * snapshot. Reject a stale endpoint generation; preserve queued/key-waiting
 * messages and live receipt deadlines. Uses the normal persistent writer. */
bool mesh_backend_clear_chat(mesh_backend_t * backend, uint32_t peer, unsigned channel,
                             uint32_t through_sequence, uint32_t history_generation,
                             size_t * removed, size_t * kept_pending);
/* Select a DM for preflight. Zero clears the selection, not already queued messages. */
void mesh_backend_prepare_peer(mesh_backend_t * backend, uint32_t peer);

#ifdef __cplusplus
}
#endif

#endif
