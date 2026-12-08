#define _GNU_SOURCE

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define ROTATE_SOCKET_NAME "rotate-control.sock"

static void
usage(const char *program)
{
	fprintf(stderr,
		"Usage: %s [OUTPUT] TRANSFORM\n"
		"Transforms: normal, rotate-90, rotate-180, rotate-270\n"
		"Aliases: 0, 90, 180, 270, portrait, landscape,\n"
		"         portrait-inverted, landscape-inverted\n",
		program);
}

int
main(int argc, char *argv[])
{
	struct sockaddr_un address = { .sun_family = AF_UNIX };
	char socket_path[sizeof(address.sun_path)];
	char command[128];
	const char *runtime_dir;
	int fd;
	int length;

	if (argc != 2 && argc != 3) {
		usage(argv[0]);
		return EXIT_FAILURE;
	}

	runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (!runtime_dir || runtime_dir[0] == '\0')
		runtime_dir = "/run/weston";

	if (snprintf(socket_path, sizeof(socket_path), "%s/%s",
		     runtime_dir, ROTATE_SOCKET_NAME) >= (int)sizeof(socket_path)) {
		fprintf(stderr, "weston-rotate: socket path is too long\n");
		return EXIT_FAILURE;
	}

	if (argc == 2)
		length = snprintf(command, sizeof(command), "%s", argv[1]);
	else
		length = snprintf(command, sizeof(command), "%s %s",
				  argv[1], argv[2]);
	if (length < 0 || length >= (int)sizeof(command)) {
		fprintf(stderr, "weston-rotate: command is too long\n");
		return EXIT_FAILURE;
	}

	fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		fprintf(stderr, "weston-rotate: socket failed: %s\n",
			strerror(errno));
		return EXIT_FAILURE;
	}

	strncpy(address.sun_path, socket_path, sizeof(address.sun_path) - 1);
	if (sendto(fd, command, (size_t)length, 0,
		   (struct sockaddr *)&address, sizeof(address)) < 0) {
		fprintf(stderr, "weston-rotate: cannot contact %s: %s\n",
			socket_path, strerror(errno));
		close(fd);
		return EXIT_FAILURE;
	}

	close(fd);
	return EXIT_SUCCESS;
}
