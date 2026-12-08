#ifndef MESHTASTIC_CHAT_STATE_H
#define MESHTASTIC_CHAT_STATE_H

#include "mesh_backend.h"
#include <string.h>

/* Navigation and drafts are session-only; message read flags are persisted by the backend. */
#define MESH_CHATS_MAX (MESH_MESSAGES_MAX + MESH_NODES_MAX + MESH_CHANNELS_MAX)
typedef struct {
    uint32_t peer, read_sequence;
    unsigned channel;
    char draft[MESH_TEXT_MAX * 4 + 1];
} mesh_chat_t;

static inline bool mesh_chat_contains(const mesh_chat_t * chat, const mesh_message_t * message) {
    return mesh_message_peer(message) == chat->peer &&
           (chat->peer != MESH_BROADCAST_NODE || chat->channel == message->channel);
}

static inline const mesh_message_t * mesh_chat_latest(const mesh_chat_t * chat, const mesh_snapshot_t * snapshot) {
    for(size_t i = snapshot->message_count; i > 0; --i)
        if(mesh_chat_contains(chat, &snapshot->messages[i - 1])) return &snapshot->messages[i - 1];
    return NULL;
}

static inline unsigned mesh_chat_unread(const mesh_chat_t * chat, const mesh_snapshot_t * snapshot) {
    unsigned count = 0;
    for(size_t i = 0; i < snapshot->message_count; ++i) {
        const mesh_message_t * message = &snapshot->messages[i];
        if(message->delivery == MESH_RECEIVED && !message->read && message->sequence > chat->read_sequence &&
           mesh_chat_contains(chat, message)) ++count;
    }
    return count;
}

#endif
