#include "ble_codec.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int hex_digit(unsigned char c)
{
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool ble_parse_payload(const char * text, bool hex, unsigned int newline,
                       uint8_t * data, size_t * size, char * error, size_t error_size)
{
    size_t n = 0;
    const char * problem = NULL;
    *size = 0;
    if(hex) {
        while(*text) {
            if(isspace((unsigned char)*text)) { ++text; continue; }
            int hi = hex_digit((unsigned char)*text++);
            if(hi < 0 || !*text) { problem = "Use complete hex bytes, for example: 48 69 0A"; break; }
            int lo = hex_digit((unsigned char)*text++);
            if(lo < 0) { problem = "Use complete hex bytes, for example: 48 69 0A"; break; }
            if(n == BLE_MAX_PAYLOAD) { problem = "Maximum message size is 512 bytes."; break; }
            data[n++] = (uint8_t)((hi << 4) | lo);
        }
    }
    else {
        n = strlen(text);
        if(n > BLE_MAX_PAYLOAD) problem = "Maximum message size is 512 bytes.";
        else memcpy(data, text, n);
    }
    size_t extra = newline == 2 ? 2 : newline == 1 ? 1 : 0;
    if(!problem && n == 0) problem = "Enter a message first.";
    if(!problem && n + extra > BLE_MAX_PAYLOAD) problem = "Message plus line ending exceeds 512 bytes.";
    if(problem) {
        snprintf(error, error_size, "%s", problem);
        return false;
    }
    if(newline == 2) data[n++] = '\r';
    if(extra) data[n++] = '\n';
    *size = n;
    if(error_size) error[0] = '\0';
    return true;
}

void ble_format_payload(const uint8_t * data, size_t size, bool hex,
                        char * output, size_t capacity)
{
    size_t used = 0;
    if(!capacity) return;
    for(size_t i = 0; i < size; ++i) {
        char piece[8];
        if(hex) snprintf(piece, sizeof(piece), i ? " %02X" : "%02X", data[i]);
        else if(data[i] == '\n') snprintf(piece, sizeof(piece), "\\n");
        else if(data[i] == '\r') snprintf(piece, sizeof(piece), "\\r");
        else if(data[i] == '\t') snprintf(piece, sizeof(piece), "\\t");
        else if(data[i] == '\\') snprintf(piece, sizeof(piece), "\\\\");
        else if(data[i] >= 32 && data[i] <= 126) { piece[0] = (char)data[i]; piece[1] = '\0'; }
        else snprintf(piece, sizeof(piece), "\\x%02X", data[i]);
        size_t length = strlen(piece);
        if(used + length >= capacity) break;
        memcpy(output + used, piece, length);
        used += length;
    }
    output[used] = '\0';
}
