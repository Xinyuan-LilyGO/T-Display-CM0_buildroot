#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <libweston/libweston.h>
#include <wayland-server-core.h>

struct idle_power {
 struct wl_listener idle_listener, wake_listener, destroy_listener;
 struct wl_event_source *timer;
 int fd, idle;
};

static int notify(void *data)
{
 struct idle_power *p = data;
 struct sockaddr_un addr = { .sun_family = AF_UNIX,
  .sun_path = "/run/weston-idle-power/control.sock" };
 const char *state = p->idle ? "idle" : "active";
 /* Repeat state every second: queue overflow and service restarts recover.
  * A missing service must never block the compositor. */
 sendto(p->fd, state, p->idle ? 4 : 6, MSG_DONTWAIT | MSG_NOSIGNAL,
        (struct sockaddr *)&addr, sizeof(addr));
 wl_event_source_timer_update(p->timer, 1000);
 return 0;
}

static void idle(struct wl_listener *listener, void *data)
{
 struct idle_power *p = wl_container_of(listener, p, idle_listener);
 (void)data;
 p->idle = 1;
 notify(p);
}

static void wake(struct wl_listener *listener, void *data)
{
 struct idle_power *p = wl_container_of(listener, p, wake_listener);
 (void)data;
 p->idle = 0;
 notify(p);
}

static void destroy(struct wl_listener *listener, void *data)
{
 struct idle_power *p = wl_container_of(listener, p, destroy_listener);
 (void)data;
 p->idle = 0;
 notify(p);
 wl_event_source_remove(p->timer);
 close(p->fd);
 wl_list_remove(&p->idle_listener.link);
 wl_list_remove(&p->wake_listener.link);
 wl_list_remove(&p->destroy_listener.link);
 free(p);
}

WL_EXPORT int wet_module_init(struct weston_compositor *ec, int *argc, char *argv[])
{
 struct idle_power *p = calloc(1, sizeof(*p));
 (void)argc; (void)argv;
 if (!p) return -1;
 p->fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
 if (p->fd < 0) { free(p); return -1; }
 p->timer = wl_event_loop_add_timer(wl_display_get_event_loop(ec->wl_display), notify, p);
 if (!p->timer) { close(p->fd); free(p); return -1; }
 p->idle_listener.notify = idle;
 p->wake_listener.notify = wake;
 p->destroy_listener.notify = destroy;
 wl_signal_add(&ec->idle_signal, &p->idle_listener);
 wl_signal_add(&ec->wake_signal, &p->wake_listener);
 wl_signal_add(&ec->destroy_signal, &p->destroy_listener);
 notify(p);
 weston_log("idle-power: nonblocking notifications enabled\n");
 return 0;
}
