/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <libwebsockets.h>
#include "ws_terminal.h"
#include "wp_common.h"
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define IO_SIZE 512
struct ws_session
{
  int master;
  pid_t child;
  int owned;
  size_t pending;
  unsigned char rx[IO_SIZE];
  unsigned char tx[LWS_PRE + IO_SIZE];
};

static int g_ready;
static int g_client;
static pid_t g_reap;

static int spawn_shell(int master, pid_t *child)
{
  char slave[32];
  if (grantpt(master) < 0 || unlockpt(master) < 0) return -errno;
  int ret = ptsname_r(master, slave, sizeof(slave));
  if (ret) return ret > 0 ? -ret : -errno;
  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attr;
  ret = posix_spawn_file_actions_init(&actions);
  if (ret) return -ret;
  ret = posix_spawnattr_init(&attr);
  if (ret)
    {
      posix_spawn_file_actions_destroy(&actions);
      return -ret;
    }
  ret = posix_spawn_file_actions_addopen(&actions, 0, slave, O_RDWR, 0);
  if (!ret) ret = posix_spawn_file_actions_adddup2(&actions, 0, 1);
  if (!ret) ret = posix_spawn_file_actions_adddup2(&actions, 0, 2);
  if (!ret) ret = posix_spawn_file_actions_addclose(&actions, master);
  struct sched_param param = {.sched_priority = CONFIG_EXAMPLES_WEBPANEL_WS_PRIORITY};
  if (!ret) ret = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDPARAM);
  if (!ret) ret = posix_spawnattr_setschedparam(&attr, &param);
  if (!ret) ret = posix_spawnattr_setstacksize(&attr, CONFIG_EXAMPLES_WEBPANEL_WS_NSH_STACKSIZE);
  char *args[] = {"nsh", NULL};
  if (!ret) ret = posix_spawn(child, "nsh", &actions, &attr, args, NULL);
  int a = posix_spawn_file_actions_destroy(&actions);
  int b = posix_spawnattr_destroy(&attr);
  if (a || b) fprintf(stderr, "WebPanel: spawn attribute cleanup failed: %d/%d\n", a, b);
  return -ret;
}

static int flush_input(struct ws_session *session)
{
  while (session->pending)
    {
      ssize_t n = write(session->master, session->rx, session->pending);
      if (n < 0 && errno == EINTR) continue;
      if (n < 0 && errno == EAGAIN) return 0;
      if (n <= 0) return -1;
      session->pending -= n;
      memmove(session->rx, session->rx + n, session->pending);
    }
  return 0;
}

static int callback(struct lws *wsi, enum lws_callback_reasons reason,
                    void *user, void *in, size_t length)
{
  struct ws_session *session = user;
  switch (reason)
    {
    case LWS_CALLBACK_FILTER_PROTOCOL_CONNECTION:
      {
        char origin[128];
        int n = lws_hdr_copy(wsi, origin, sizeof(origin), WSI_TOKEN_ORIGIN);
        return n <= 0 || !wp_origin(origin) || g_client ? -1 : 0;
      }
    case LWS_CALLBACK_ESTABLISHED:
      if (g_client) return -1;
      g_client = 1;
      session->owned = 1;
      session->child = -1;
      session->master = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
      if (session->master < 3) goto io_error;
      int flags = fcntl(session->master, F_GETFL);
      if (flags < 0 || fcntl(session->master, F_SETFL, flags | O_NONBLOCK) < 0 ||
          spawn_shell(session->master, &session->child) < 0) goto io_error;
      session->pending = 0;
      lws_set_timer_usecs(wsi, 50000);
      break;
    case LWS_CALLBACK_RECEIVE:
      if (length > sizeof(session->rx) - session->pending) goto io_error;
      memcpy(session->rx + session->pending, in, length);
      session->pending += length;
      if (flush_input(session) < 0) goto io_error;
      lws_set_timer_usecs(wsi, 10000);
      break;
    case LWS_CALLBACK_SERVER_WRITEABLE:
      if (flush_input(session) < 0) goto io_error;
      ssize_t n = read(session->master, session->tx + LWS_PRE, IO_SIZE);
      if (n > 0)
        {
          if (lws_write(wsi, session->tx + LWS_PRE, n, LWS_WRITE_TEXT) != n)
            goto io_error;
        }
      else if (n == 0 || (errno != EAGAIN && errno != EINTR)) goto io_error;
      lws_set_timer_usecs(wsi, n > 0 ? 10000 : 50000);
      break;
    case LWS_CALLBACK_TIMER:
      lws_callback_on_writable(wsi);
      break;
    case LWS_CALLBACK_CLOSED:
      if (!session->owned) break;
      session->owned = 0;
      if (session->master >= 0 && close(session->master) < 0)
        {
          fprintf(stderr, "WebPanel: PTY close failed; reset before reuse\n");
          g_reap = -1;
          break;
        }
      session->master = -1;
      /* EOF lets NSH finish without killing a task inside filesystem I/O. */
      if (session->child > 0) g_reap = session->child;
      else g_client = 0;
      break;
    default:
      break;
    }
  return 0;
io_error:
  fprintf(stderr, "WebPanel: terminal I/O/startup failure; disconnecting\n");
  return -1;
}

static const struct lws_protocols g_protocols[] =
{
  {"", callback, sizeof(struct ws_session), IO_SIZE, 0, NULL, 0},
  LWS_PROTOCOL_LIST_TERM
};

static int daemon_main(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  struct lws_context_creation_info info;
  memset(&info, 0, sizeof(info));
  info.port = CONFIG_EXAMPLES_WEBPANEL_WS_PORT;
  info.protocols = g_protocols;
  info.fd_limit_per_thread = 8;
  info.max_http_header_pool = 2;
  info.max_http_header_data = 1024;
  info.pt_serv_buf_size = 1024;
  lws_set_log_level(LLL_ERR | LLL_WARN, NULL);
  struct lws_context *context = lws_create_context(&info);
  if (!context)
    {
      fprintf(stderr, "WebPanel: WebSocket context creation failed\n");
      __atomic_store_n(&g_ready, -1, __ATOMIC_RELEASE);
      return 1;
    }
  __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
  while (lws_service(context, 100) >= 0)
    {
      if (g_reap > 0)
        {
          int status;
          pid_t result = waitpid(g_reap, &status, WNOHANG);
          if (result == g_reap)
            {
              g_reap = 0;
              g_client = 0;
            }
          else if (result < 0 && errno != EINTR)
            {
              fprintf(stderr, "WebPanel: NSH reaping failed; reset before reuse\n");
              g_reap = -1;
            }
        }
    }
  lws_context_destroy(context);
  __atomic_store_n(&g_ready, -1, __ATOMIC_RELEASE);
  fprintf(stderr, "WebPanel: WebSocket daemon exited; reset before reuse\n");
  return 1;
}

int ws_terminal_start(void)
{
  int expected = 0;
  if (!__atomic_compare_exchange_n(&g_ready, &expected, 2, 0,
                                   __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    return -EBUSY;
  int pid = task_create("webpanel-ws", CONFIG_EXAMPLES_WEBPANEL_WS_PRIORITY,
                        CONFIG_EXAMPLES_WEBPANEL_WS_STACKSIZE, daemon_main, NULL);
  if (pid < 0)
    {
      __atomic_store_n(&g_ready, 0, __ATOMIC_RELEASE);
      return -errno;
    }
  for (int i = 0; i < 500; i++)
    {
      int state = __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE);
      if (state == 1) return pid;
      if (state < 0) return -EIO;
      usleep(10000);
    }
  return -ETIMEDOUT;
}
