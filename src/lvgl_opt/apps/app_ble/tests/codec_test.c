#include "ble_codec.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t data[BLE_MAX_PAYLOAD];
    size_t size;
    char error[128], formatted[BLE_MAX_PAYLOAD * 4 + 1];
    assert(ble_parse_payload("Hello", false, 2, data, &size, error, sizeof(error)));
    assert(size == 7 && memcmp(data, "Hello\r\n", 7) == 0);
    assert(ble_parse_payload("00 01 7f80\tFE\nff", true, 0, data, &size, error, sizeof(error)));
    const uint8_t binary[] = { 0, 1, 127, 128, 254, 255 };
    assert(size == sizeof(binary) && memcmp(data, binary, size) == 0);
    ble_format_payload(data, size, true, formatted, sizeof(formatted));
    assert(strcmp(formatted, "00 01 7F 80 FE FF") == 0);
    ble_format_payload(data, size, false, formatted, sizeof(formatted));
    assert(strcmp(formatted, "\\x00\\x01\\x7F\\x80\\xFE\\xFF") == 0);
    const char * invalid[] = { "", "  ", "0", "0G", "0 1", "0xFF", "00:FF", "123" };
    for(size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        assert(!ble_parse_payload(invalid[i], true, 0, data, &size, error, sizeof(error)));
        assert(size == 0 && error[0]);
    }
    char long_text[BLE_MAX_PAYLOAD + 2];
    memset(long_text, 'A', sizeof(long_text));
    long_text[BLE_MAX_PAYLOAD] = 0;
    assert(ble_parse_payload(long_text, false, 0, data, &size, error, sizeof(error)) && size == BLE_MAX_PAYLOAD);
    assert(!ble_parse_payload(long_text, false, 1, data, &size, error, sizeof(error)));
    long_text[BLE_MAX_PAYLOAD] = 'A';
    long_text[BLE_MAX_PAYLOAD + 1] = 0;
    assert(!ble_parse_payload(long_text, false, 0, data, &size, error, sizeof(error)));
    char long_hex[BLE_MAX_PAYLOAD * 2 + 3];
    memset(long_hex, 'F', sizeof(long_hex));
    long_hex[BLE_MAX_PAYLOAD * 2] = 0;
    assert(ble_parse_payload(long_hex, true, 0, data, &size, error, sizeof(error)) && size == BLE_MAX_PAYLOAD);
    long_hex[BLE_MAX_PAYLOAD * 2] = 'F';
    long_hex[BLE_MAX_PAYLOAD * 2 + 2] = 0;
    assert(!ble_parse_payload(long_hex, true, 0, data, &size, error, sizeof(error)));
    assert(ble_parse_payload("\xE4\xBD\xA0\xE5\xA5\xBD", false, 0, data, &size, error, sizeof(error)) && size == 6);
    uint8_t controls[] = { 'A', '\r', '\n', '\t', '\\', 0 };
    ble_format_payload(controls, sizeof(controls), false, formatted, sizeof(formatted));
    assert(strcmp(formatted, "A\\r\\n\\t\\\\\\x00") == 0);
    char small[5] = { 'X', 'X', 'X', 'X', 'Z' };
    ble_format_payload(binary, sizeof(binary), false, small, 4);
    assert(small[0] == 0 && small[4] == 'Z');
    puts("BLE payload tests passed");
    return 0;
}
