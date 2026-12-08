#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <libweston/libweston.h>
#include <wayland-server-core.h>

#define ROTATE_SOCKET_NAME "rotate-control.sock"
#define COMMAND_SIZE 128

struct rotate_control {
	struct weston_compositor *compositor;
	struct wl_event_source *event_source;
	struct wl_listener destroy_listener;
	int socket_fd;
	char socket_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
};

static const char *
normalize_transform(const char *value)
{
	if (strcmp(value, "0") == 0 || strcmp(value, "portrait") == 0)
		return "normal";
	if (strcmp(value, "90") == 0 || strcmp(value, "landscape") == 0)
		return "rotate-90";
	if (strcmp(value, "180") == 0 ||
	    strcmp(value, "portrait-inverted") == 0)
		return "rotate-180";
	if (strcmp(value, "270") == 0 ||
	    strcmp(value, "landscape-inverted") == 0)
		return "rotate-270";

	return value;
}

static struct weston_output *
find_output(struct rotate_control *control, const char *name)
{
	struct weston_output *output;

	wl_list_for_each(output, &control->compositor->output_list, link) {
		if (!output->enabled)
			continue;
		if (!name || strcmp(name, output->name) == 0)
			return output;
	}

	return NULL;
}

static char *
trim(char *text)
{
	char *end;

	while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
		text++;

	end = text + strlen(text);
	while (end > text &&
	       (end[-1] == ' ' || end[-1] == '\t' ||
	        end[-1] == '\r' || end[-1] == '\n'))
		*--end = '\0';

	return text;
}

static int
handle_command(int fd, uint32_t mask, void *data)
{
	struct rotate_control *control = data;
	struct weston_output *output;
	char buffer[COMMAND_SIZE];
	char *output_name = NULL;
	char *transform_name;
	char *separator;
	uint32_t transform;
	ssize_t length;

	(void)mask;

	length = recv(fd, buffer, sizeof(buffer) - 1, 0);
	if (length < 0) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			weston_log("rotate-control: recv failed: %s\n", strerror(errno));
		return 0;
	}

	buffer[length] = '\0';
	transform_name = trim(buffer);
	separator = strpbrk(transform_name, " \t");
	if (separator) {
		*separator++ = '\0';
		output_name = transform_name;
		transform_name = trim(separator);
	}

	transform_name = (char *)normalize_transform(transform_name);
	if (weston_parse_transform(transform_name, &transform) < 0) {
		weston_log("rotate-control: invalid transform '%s'\n",
			   transform_name);
		return 0;
	}

	output = find_output(control, output_name);
	if (!output) {
		weston_log("rotate-control: output '%s' was not found\n",
			   output_name ? output_name : "<first-enabled>");
		return 0;
	}

	if (output->transform == transform)
		return 0;

	weston_output_set_transform(output, transform);
	wl_signal_emit(&control->compositor->output_resized_signal, output);
	weston_compositor_damage_all(control->compositor);
	weston_compositor_schedule_repaint(control->compositor);

	weston_log("rotate-control: output %s changed to %s (%dx%d)\n",
		   output->name, weston_transform_to_string(transform),
		   output->width, output->height);

	return 0;
}

static void
destroy_rotate_control(struct wl_listener *listener, void *data)
{
	struct rotate_control *control =
		(void *)((char *)listener -
			 offsetof(struct rotate_control, destroy_listener));

	(void)data;

	if (control->event_source)
		wl_event_source_remove(control->event_source);
	if (control->socket_fd >= 0)
		close(control->socket_fd);
	unlink(control->socket_path);
	wl_list_remove(&control->destroy_listener.link);
	free(control);
}

WL_EXPORT int
wet_module_init(struct weston_compositor *compositor, int *argc, char *argv[])
{
	struct rotate_control *control;
	struct sockaddr_un address = { .sun_family = AF_UNIX };
	struct wl_event_loop *event_loop;
	const char *runtime_dir;
	int flags;

	(void)argc;
	(void)argv;

	control = calloc(1, sizeof(*control));
	if (!control)
		return -1;

	control->compositor = compositor;
	control->socket_fd = -1;
	runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (!runtime_dir || runtime_dir[0] == '\0')
		runtime_dir = "/run/weston";

	if (snprintf(control->socket_path, sizeof(control->socket_path),
		     "%s/%s", runtime_dir, ROTATE_SOCKET_NAME) >=
	    (int)sizeof(control->socket_path)) {
		weston_log("rotate-control: socket path is too long\n");
		free(control);
		return -1;
	}

	control->socket_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (control->socket_fd < 0) {
		weston_log("rotate-control: socket failed: %s\n", strerror(errno));
		free(control);
		return -1;
	}

	flags = fcntl(control->socket_fd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(control->socket_fd, F_SETFL, flags | O_NONBLOCK);

	strncpy(address.sun_path, control->socket_path,
		sizeof(address.sun_path) - 1);
	unlink(control->socket_path);
	if (bind(control->socket_fd, (struct sockaddr *)&address,
		 sizeof(address)) < 0) {
		weston_log("rotate-control: bind %s failed: %s\n",
			   control->socket_path, strerror(errno));
		close(control->socket_fd);
		free(control);
		return -1;
	}
	chmod(control->socket_path, 0600);

	event_loop = wl_display_get_event_loop(compositor->wl_display);
	control->event_source = wl_event_loop_add_fd(event_loop,
		control->socket_fd, WL_EVENT_READABLE, handle_command, control);
	if (!control->event_source) {
		weston_log("rotate-control: failed to add socket to event loop\n");
		close(control->socket_fd);
		unlink(control->socket_path);
		free(control);
		return -1;
	}

	control->destroy_listener.notify = destroy_rotate_control;
	wl_signal_add(&compositor->destroy_signal, &control->destroy_listener);
	weston_log("rotate-control: listening on %s\n", control->socket_path);

	return 0;
}
