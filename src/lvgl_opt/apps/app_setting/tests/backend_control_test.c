#include <assert.h>
#include "../src/settings_backend_wpa.c"

static bool process_running(long pid)
{
    char path[64], line[1024];
    snprintf(path, sizeof(path), "/proc/%ld/stat", pid);
    FILE * file = fopen(path, "r");
    if(file == NULL) return false;
    bool read_ok = fgets(line, sizeof(line), file) != NULL;
    fclose(file);
    if(!read_ok) return false;
    char * end = strrchr(line, ')');
    return end != NULL && end[1] == ' ' && end[2] != 'Z' && end[2] != 'X';
}

static void test_deadline_and_children(void)
{
    char output[1024];
    char * command[] = {
        "sh", "-c", "trap '' TERM; sleep 30 & echo $!; wait", NULL
    };
    int64_t start = monotonic_milliseconds();
    operation_deadline = start + 400;
    assert(run_command(command, output, sizeof(output)) == 124);
    assert(monotonic_milliseconds() - start < 1500);
    long child = strtol(output, NULL, 10);
    assert(child > 0);
    for(int i = 0; i < 50 && process_running(child); i++) usleep(10000);
    assert(!process_running(child));
    char * next[] = { "sh", "-c", "echo should-not-run", NULL };
    assert(run_command(next, output, sizeof(output)) == 124);
    assert(strstr(output, "should-not-run") == NULL);
    operation_deadline = 0;
}

static void test_shared_deadline(void)
{
    char output[128];
    char * first[] = { "sh", "-c", "sleep 0.2", NULL };
    char * second[] = { "sh", "-c", "sleep 30", NULL };
    int64_t start = monotonic_milliseconds();
    operation_deadline = start + 700;
    assert(run_command(first, output, sizeof(output)) == 0);
    assert(run_command(second, output, sizeof(output)) == 124);
    assert(monotonic_milliseconds() - start < 1500);
    operation_deadline = 0;
}

static void * cancellable_command(void * data)
{
    command_backend = data;
    operation_deadline = monotonic_milliseconds() + BT_SCAN_TIMEOUT_MS;
    char output[128];
    char * command[] = { "sh", "-c", "sleep 30 & wait", NULL };
    assert(run_command(command, output, sizeof(output)) == 125);
    assert(strcmp(output, "Scan stopped") == 0);
    assert(run_command(command, output, sizeof(output)) == 125);
    return NULL;
}

static void test_cancellation(void)
{
    settings_backend_t backend;
    settings_backend_init(&backend);
    backend.busy = true;
    backend.task = SETTINGS_TASK_BT_SCAN;
    pthread_t thread;
    assert(pthread_create(&thread, NULL, cancellable_command, &backend) == 0);
    usleep(300000);
    int64_t start = monotonic_milliseconds();
    assert(settings_backend_cancel_scan(&backend));
    assert(pthread_join(thread, NULL) == 0);
    assert(monotonic_milliseconds() - start < 1000);

    /* A cancelled scan must publish completion so a subsequent task can start. */
    worker_main(&backend);
    settings_backend_result_t result;
    assert(settings_backend_poll(&backend, &result));
    assert(result.cancelled && !result.success && !backend.busy);
    assert(!settings_backend_cancel_scan(&backend));
    assert(settings_backend_submit(&backend, SETTINGS_TASK_NONE, false,
                                   SETTINGS_WIFI_SECURITY_UNKNOWN, NULL, NULL));
    bool ready = false;
    for(int i = 0; i < 100 && !ready; i++) {
        usleep(10000);
        ready = settings_backend_poll(&backend, &result);
    }
    assert(ready && !result.cancelled && !result.timed_out);
    command_backend = NULL;
    operation_deadline = 0;
    settings_backend_deinit(&backend);
}

static void test_scan_names(void)
{
    const char * events =
        "[NEW] Device 00:11:22:33:44:55 Cached speaker\n"
        "[bluetoothctl]> scan on\r\nDiscovery started\n"
        "\x1b[0;92m[NEW]\x1b[0m Device 4E:3F:1D:1E:28:76 NGMcCiBqWTygfTvGoTy6L9ukY\n"
        "[NEW] Device C7:BC:B4:F8:26:42 C7-BC-B4-F8-26-42\n"
        "[CHG] Device C7:BC:B4:F8:26:42 RSSI: 0xffffffc7 (-57)\n"
        "[CHG] Device C7:BC:B4:F8:26:42 Name: Meshtastic_2642\n"
        "[CHG] Device C7:BC:B4:F8:26:42 Alias: C7-BC-B4-F8-26-42\n"
        "[CHG] Device C7:BC:B4:F8:26:42 Alias: Local alias\n"
        "[NEW] Device F8:C4:AE:13:01:E3 SIBYL Pro1-APP\n"
        "[NEW] Device 75:BB:75:46:27:BB 75-BB-75-46-27-BB\n"
        "[DEL] Device 00:11:22:33:44:66 Removed device\n"
        "Discovery stopped\n"
        "[NEW] Device 00:11:22:33:44:77 After scan\n";
    bt_scan_stream_t stream = {0};
    /* Exercise every possible read boundary, including inside ANSI escapes. */
    for(size_t i = 0; i < strlen(events); i++) feed_bt_scan_stream(&stream, events + i, 1);
    bt_scan_addresses_t scanned = stream.observed;
    assert(scanned.started && scanned.count == 4);
    assert(strcmp(scanned.name[0], "NGMcCiBqWTygfTvGoTy6L9ukY") == 0);
    assert(strcmp(scanned.name[1], "Meshtastic_2642") == 0);
    assert(strcmp(scanned.name[2], "SIBYL Pro1-APP") == 0);
    assert(scanned.name[3][0] == '\0');
    assert(!bt_scan_contains(&scanned, "00:11:22:33:44:55"));
    assert(!bt_scan_contains(&scanned, "00:11:22:33:44:66"));
    assert(!bt_scan_contains(&scanned, "00:11:22:33:44:77"));
    memset(&stream, 0, sizeof(stream));
    const char * cached = "[NEW] Device 00:11:22:33:44:55 Cached speaker\n";
    feed_bt_scan_stream(&stream, cached, strlen(cached));
    assert(!stream.observed.started && stream.observed.count == 0);
}

static void feed_text(bt_scan_stream_t * stream, const char * text)
{
    feed_bt_scan_stream(stream, text, strlen(text));
}

static void test_live_names_and_connected(void)
{
    bt_scan_stream_t stream = {0};
    settings_backend_result_t result = {0};
    feed_text(&stream, "[NEW] Device 00:11:22:33:44:55 Cached speaker\n");
    feed_text(&stream, "[NEW] Device 00:11:22:33:44:66 Known keyboard\n");
    build_bt_scan_result(&stream, &result);
    assert(result.bluetooth_count == 0);
    stream.requested = true;
    feed_text(&stream, "Device 00:11:22:33:44:88 Unsolicited startup device\nVersion 5.86\n");
    feed_text(&stream, "Device 00:11:22:33:44:77 Connected speaker\n");
    feed_text(&stream, "Version 5.86\nDiscovery started\n");
    feed_text(&stream, "[CHG] Device 00:11:22:33:44:66 RSSI: -50\n");
    feed_text(&stream, "[NEW] Device C7:BC:B4:F8:26:42 C7-BC-B4-F8-26-42\n");
    build_bt_scan_result(&stream, &result);
    assert(result.bluetooth_count == 3);
    assert(result.bluetooth[0].connected);
    assert(strcmp(result.bluetooth[1].name, "Known keyboard") == 0);
    assert(strcmp(result.bluetooth[2].name, "Unnamed device") == 0);
    feed_text(&stream, "[CHG] Device C7:BC:B4:F8:26:42 Name: Meshtastic_2642\n");
    build_bt_scan_result(&stream, &result);
    assert(strcmp(result.bluetooth[2].name, "Meshtastic_2642") == 0);
    feed_text(&stream, "[CHG] Device 00:11:22:33:44:77 Connected: no\n");
    feed_text(&stream, "[DEL] Device C7:BC:B4:F8:26:42 Meshtastic_2642\n");
    build_bt_scan_result(&stream, &result);
    assert(result.bluetooth_count == 1);
    assert(strcmp(result.bluetooth[0].address, "00:11:22:33:44:66") == 0);
}

static void test_list_limit(void)
{
    bt_scan_stream_t stream = {0};
    settings_backend_result_t result = {0};
    stream.requested = true;
    feed_text(&stream, "Version 5.86\nDevice 00:11:22:33:44:FF Connected speaker\nVersion 5.86\nDiscovery started\n");
    for(int i = 0; i < 12; i++) {
        char line[128];
        snprintf(line, sizeof(line), "[NEW] Device 00:11:22:33:44:%02X 00-11-22-33-44-%02X\n", i, i);
        feed_text(&stream, line);
    }
    feed_text(&stream, "[CHG] Device 00:11:22:33:44:0B Name: Late name\n");
    build_bt_scan_result(&stream, &result);
    assert(result.bluetooth_count == SETTINGS_MAX_BT_DEVICES);
    assert(result.bluetooth[0].connected);
    assert(strcmp(result.bluetooth[1].name, "Late name") == 0);
}

static void test_scan_control_and_overflow(void)
{
    bt_scan_stream_t stream = {0};
    feed_text(&stream, "[bluetoothctl]> Discovery started\n");
    feed_text(&stream, "[NEW] Device 00:11:22:33:44:55 Discovery stopped\n");
    feed_text(&stream, "[CHG] Device 00:11:22:33:44:55 Name: Failed to start discovery\n");
    assert(stream.discovering && !stream.failed && stream.observed.count == 1);
    char oversized[2048];
    memset(oversized, 'x', sizeof(oversized));
    feed_bt_scan_stream(&stream, oversized, sizeof(oversized));
    feed_text(&stream, "Discovery stopped\n");
    assert(stream.discovering);
    feed_text(&stream, "Discovery stopped\n");
    assert(!stream.discovering);
}

static void test_partial_result(void)
{
    settings_backend_t backend;
    settings_backend_init(&backend);
    backend.busy = true;
    backend.task = SETTINGS_TASK_BT_SCAN;
    command_backend = &backend;
    settings_backend_result_t result = { .task = SETTINGS_TASK_BT_SCAN };
    settings_backend_result_t received;
    publish_bt_scan_result(&result);
    assert(settings_backend_poll(&backend, &received));
    assert(received.partial && backend.busy);
    assert(!settings_backend_submit(&backend, SETTINGS_TASK_NONE, false,
                                    SETTINGS_WIFI_SECURITY_UNKNOWN, NULL, NULL));
    assert(settings_backend_cancel_scan(&backend));
    publish_bt_scan_result(&result);
    assert(!settings_backend_poll(&backend, &received));
    command_backend = NULL;
    settings_backend_deinit(&backend);
}

static char * const mock_scan_command[] = {
    "sh", "-c",
    "printf '[NEW] Device 00:11:22:33:44:55 Cached speaker\\nAgent registered\\n'; "
    "while IFS= read -r command; do case \"$command\" in "
    "'version') printf 'Version 5.86\\n';; "
    "'devices Connected') printf 'Device 00:11:22:33:44:66 Connected keyboard\\n';; "
    "'scan on') printf 'Discovery started\\n[NEW] Device C7:BC:B4:F8:26:42 C7-BC-B4-F8-26-42\\n'; "
    "sleep 0.15; printf '[CHG] Device C7:BC:B4:F8:26:42 Name: Meshtastic_2642\\n';; "
    "'scan off') printf 'Discovery stopped\\n';; 'quit') exit 0;; esac; done", NULL
};

static void test_scan_session(void)
{
    settings_backend_result_t result = { .task = SETTINGS_TASK_BT_SCAN };
    int64_t start = monotonic_milliseconds();
    operation_deadline = start + BT_SCAN_TIMEOUT_MS;
    run_bt_scan_session(mock_scan_command, &result);
    assert(result.success && result.bluetooth_count == 2);
    assert(result.bluetooth[0].connected);
    assert(strcmp(result.bluetooth[1].name, "Meshtastic_2642") == 0);
    assert(monotonic_milliseconds() - start >= BT_DISCOVERY_MS);
    assert(monotonic_milliseconds() - start < BT_DISCOVERY_MS + 1500);
    operation_deadline = 0;
}

static void * cancellable_scan_session(void * data)
{
    settings_backend_t * backend = data;
    command_backend = backend;
    operation_deadline = monotonic_milliseconds() + BT_SCAN_TIMEOUT_MS;
    settings_backend_result_t result = { .task = SETTINGS_TASK_BT_SCAN };
    run_bt_scan_session(mock_scan_command, &result);
    assert(operation_cancelled());
    assert(result.bluetooth_count == 2);
    return NULL;
}

static void test_live_session_cancellation(void)
{
    settings_backend_t backend;
    settings_backend_init(&backend);
    backend.busy = true;
    backend.task = SETTINGS_TASK_BT_SCAN;
    pthread_t thread;
    int64_t start = monotonic_milliseconds();
    assert(pthread_create(&thread, NULL, cancellable_scan_session, &backend) == 0);
    bool named = false;
    while(monotonic_milliseconds() - start < 2000) {
        settings_backend_result_t result;
        if(settings_backend_poll(&backend, &result)) {
            assert(result.partial);
            if(result.bluetooth_count == 2 && strcmp(result.bluetooth[1].name, "Meshtastic_2642") == 0) {
                named = true;
                break;
            }
        }
        usleep(10000);
    }
    assert(named);
    start = monotonic_milliseconds();
    assert(settings_backend_cancel_scan(&backend));
    assert(pthread_join(thread, NULL) == 0);
    assert(monotonic_milliseconds() - start < 1000);
    settings_backend_deinit(&backend);
}

static void test_failed_scan_sessions(void)
{
    char * silent[] = { "sh", "-c", "sleep 30", NULL };
    char * failed[] = { "sh", "-c", "printf 'Agent registered\\n'; read line; printf 'Failed to start discovery: org.bluez.Error.NotReady\\n'; sleep 30", NULL };
    settings_backend_result_t result = {0};
    int64_t start = monotonic_milliseconds();
    run_bt_scan_session(failed, &result);
    assert(!result.success && strstr(result.message, "NotReady") != NULL);
    assert(monotonic_milliseconds() - start < 1000);
    start = monotonic_milliseconds();
    memset(&result, 0, sizeof(result));
    run_bt_scan_session(silent, &result);
    assert(!result.success);
    assert(monotonic_milliseconds() - start < 3500);
    assert(send_bt_scan_command(-1, "scan on\n") == false);

    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    close(sockets[1]);
    /* A child exiting before a write must not terminate the app with SIGPIPE. */
    assert(!send_bt_scan_command(sockets[0], "scan on\n"));
    close(sockets[0]);

    start = monotonic_milliseconds();
    operation_deadline = start + 150;
    memset(&result, 0, sizeof(result));
    run_bt_scan_session(silent, &result);
    assert(!result.success && operation_expired());
    assert(monotonic_milliseconds() - start < 1000);
    operation_deadline = 0;
}

static void test_name_survives_property_failure(void)
{
    settings_backend_result_t result;
    memset(&result, 0, sizeof(result));
    settings_bt_device_t device = {
        .address = "C7:BC:B4:F8:26:42",
        .name = "Meshtastic_2642",
        .connected = false
    };
    add_bluetooth_device(&result, &device);
    snprintf(device.name, sizeof(device.name), "Unnamed device");
    device.connected = true;
    add_bluetooth_device(&result, &device);
    assert(result.bluetooth_count == 1);
    assert(result.bluetooth[0].connected);
    assert(strcmp(result.bluetooth[0].name, "Meshtastic_2642") == 0);
}

int main(void)
{
    test_scan_names();
    test_name_survives_property_failure();
    test_live_names_and_connected();
    test_list_limit();
    test_scan_control_and_overflow();
    test_partial_result();
    test_scan_session();
    test_live_session_cancellation();
    test_failed_scan_sessions();
    test_deadline_and_children();
    test_shared_deadline();
    test_cancellation();
    puts("Backend live scan, names, timeout and cancellation tests passed.");
    return 0;
}
