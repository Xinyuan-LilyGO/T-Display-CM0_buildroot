#include <assert.h>
#include <sys/stat.h>
#include "../src/settings_backend_wpa.c"

static void write_mock(const char * path, const char * body)
{
    FILE * file = fopen(path, "w");
    assert(file != NULL);
    assert(fprintf(file, "#!/bin/sh\n%s\n", body) > 0);
    assert(fclose(file) == 0);
    assert(chmod(path, 0700) == 0);
}

int main(void)
{
    char directory[] = "/tmp/app-setting-shutdown-XXXXXX";
    assert(mkdtemp(directory) != NULL);
    char systemctl_path[256], poweroff_path[256];
    snprintf(systemctl_path, sizeof(systemctl_path), "%s/systemctl", directory);
    snprintf(poweroff_path, sizeof(poweroff_path), "%s/poweroff", directory);
    const char * original_path = getenv("PATH");
    char * saved_path = original_path ? strdup(original_path) : NULL;
    assert(original_path == NULL || saved_path != NULL);

    /* The only reachable shutdown executables are our local shell mocks. */
    assert(setenv("PATH", directory, 1) == 0);
    write_mock(systemctl_path,
               "[ \"$#\" -eq 3 ] && [ \"$1\" = '--no-ask-password' ] && "
               "[ \"$2\" = '--no-block' ] && [ \"$3\" = 'poweroff' ]");
    write_mock(poweroff_path, "[ \"$#\" -eq 0 ]");

    settings_backend_result_t result = { .task = SETTINGS_TASK_SHUTDOWN };
    shutdown_system(&result, true);
    assert(result.success && strcmp(result.message, "Shutting down...") == 0);
    shutdown_system(&result, false);
    assert(result.success);

    /* A refused systemd request must not fall back to another shutdown command. */
    write_mock(systemctl_path, "printf 'Simulated refusal\\n' >&2; exit 1");
    shutdown_system(&result, true);
    assert(!result.success && strstr(result.message, "Simulated refusal") != NULL);
    assert(unlink(systemctl_path) == 0);
    shutdown_system(&result, true);
    assert(!result.success && strstr(result.message, "unavailable") != NULL);
    assert(unlink(poweroff_path) == 0);
    shutdown_system(&result, false);
    assert(!result.success && strstr(result.message, "unavailable") != NULL);

    if(saved_path != NULL) {
        assert(setenv("PATH", saved_path, 1) == 0);
        free(saved_path);
    }
    else assert(unsetenv("PATH") == 0);
    assert(rmdir(directory) == 0);
    puts("Shutdown mock tests passed; no real shutdown commands were run.");
    return 0;
}
