/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "netutils/telnetc.h"

static bool g_active;
static volatile sig_atomic_t g_stop;

struct session
{
  struct telnet_s *wire;
  int socket;
  int error;
  bool echo;
};

static const struct telnet_telopt_s g_options[] =
{
  {TELNET_TELOPT_ECHO, TELNET_WONT, TELNET_DO},
  {TELNET_TELOPT_SGA, TELNET_WILL, TELNET_DO},
  {TELNET_TELOPT_TTYPE, TELNET_WILL, TELNET_DONT},
  {-1, 0, 0}
};

static void stop_session(int signal)
{
  (void)signal;
  g_stop = 1;
}

static int64_t milliseconds(void)
{
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
    {
      return -1;
    }
  return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int wait_socket(int fd, short events, int64_t deadline)
{
  struct pollfd descriptor = {fd, events, 0};
  while (!g_stop)
    {
      int64_t now = milliseconds();
      if (now < 0)
        {
          return -errno;
        }
      if (now >= deadline)
        {
          return -ETIMEDOUT;
        }
      int ret = poll(&descriptor, 1, (int)(deadline - now));
      if (ret > 0)
        {
          return 0;
        }
      if (ret < 0 && errno != EINTR)
        {
          return -errno;
        }
    }
  return -EINTR;
}

/* NuttX's unbuffered TCP poll reports POLLOUT on periodic ticks while still
 * in SYN_SENT, so only a successful getpeername() proves the handshake.
 */
static int wait_connected(int fd, int64_t deadline)
{
  while (true)
    {
      struct sockaddr_storage peer;
      socklen_t length = sizeof(peer);
      int socket_error = 0;
      socklen_t size = sizeof(socket_error);
      int result = wait_socket(fd, POLLOUT, deadline);
      if (result != 0)
        {
          return result;
        }
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &size) < 0)
        {
          return -errno;
        }
      if (socket_error != 0)
        {
          return -socket_error;
        }
      if (getpeername(fd, (struct sockaddr *)&peer, &length) == 0)
        {
          return 0;
        }
      if (errno != ENOTCONN)
        {
          return -errno;
        }
      usleep(50000);
    }
}

static void event_handler(struct telnet_s *wire, union telnet_event_u *event,
                          void *argument)
{
  struct session *session = argument;
  if (session->error != 0 || g_stop)
    {
      return;
    }
  switch (event->type)
    {
      case TELNET_EV_DATA:
        if (fwrite(event->data.buffer, 1, event->data.size, stdout) !=
            event->data.size || fflush(stdout) != 0)
          {
            session->error = -EIO;
          }
        break;
      case TELNET_EV_SEND:
        {
          const char *data = event->data.buffer;
          size_t left = event->data.size;
          int64_t now = milliseconds();
          if (now < 0)
            {
              session->error = -errno;
              break;
            }
          int64_t deadline = now + 10000;
          while (left > 0 && session->error == 0)
            {
              session->error = wait_socket(session->socket, POLLOUT, deadline);
              if (session->error != 0)
                {
                  break;
                }
              ssize_t sent = send(session->socket, data, left, 0);
              if (sent > 0)
                {
                  data += sent;
                  left -= sent;
                }
              else if (sent == 0)
                {
                  session->error = -EIO;
                }
              else if (errno != EINTR && errno != EAGAIN)
                {
                  session->error = -errno;
                }
            }
        }
        break;
      case TELNET_EV_WILL:
        if (event->neg.telopt == TELNET_TELOPT_ECHO)
          {
            session->echo = false;
          }
        break;
      case TELNET_EV_WONT:
        if (event->neg.telopt == TELNET_TELOPT_ECHO)
          {
            session->echo = true;
          }
        break;
      case TELNET_EV_TTYPE:
        if (event->ttype.cmd == TELNET_TTYPE_SEND)
          {
            telnet_ttype_is(wire, "vt100");
          }
        break;
      case TELNET_EV_WARNING:
      case TELNET_EV_ERROR:
        session->error = -EPROTO;
        break;
      default:
        break;
    }
}

static int connect_host(const char *host, const char *port)
{
  struct addrinfo hints = {0};
  struct addrinfo *addresses;
  int attempts = 0;
  int result = -EHOSTUNREACH;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  int error = getaddrinfo(host, port, &hints, &addresses);
  if (error != 0)
    {
      fprintf(stderr, "telnet: DNS/address resolution failed (%d)\n", error);
      return -EHOSTUNREACH;
    }
  for (struct addrinfo *address = addresses; address != NULL && attempts < 4 &&
       !g_stop; address = address->ai_next, attempts++)
    {
      int fd = socket(address->ai_family, address->ai_socktype, 0);
      if (fd < 0)
        {
          result = -errno;
          continue;
        }
      int flags = fcntl(fd, F_GETFL);
      if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        {
          result = -errno;
          close(fd);
          continue;
        }
      int64_t now = milliseconds();
      if (now < 0)
        {
          result = -errno;
          close(fd);
          break;
        }
      int ret = connect(fd, address->ai_addr, address->ai_addrlen);
      result = ret == 0 ? 0 : -errno;
      if (result == -EINPROGRESS)
        {
          result = wait_connected(fd, now + 10000);
        }
      if (result == 0)
        {
          freeaddrinfo(addresses);
          return fd;
        }
      close(fd);
    }
  freeaddrinfo(addresses);
  return g_stop ? -EINTR : result;
}

int main(int argc, char **argv)
{
  struct session session = {.socket = -1};
  struct termios original;
  struct termios terminal;
  struct sigaction action = {0};
  struct sigaction old_interrupt;
  struct sigaction old_terminate;
  struct sigaction old_pipe;
  bool interrupt_set = false;
  bool terminate_set = false;
  bool pipe_set = false;
  bool terminal_set = false;
  bool expected = false;
  int ret = 0;
  char *end;
  const char *port = argc == 3 ? argv[2] : "23";

  if (argc == 2 && strcmp(argv[1], "-h") == 0)
    {
      puts("Usage: telnet HOST [PORT]\n"
           "IPv4/DNS, plaintext; Ctrl+] or Ctrl+C disconnects.");
      return 0;
    }
  if (argc < 2 || argc > 3 || strlen(argv[1]) == 0 ||
      strlen(argv[1]) > 253)
    {
      fprintf(stderr, "Usage: telnet HOST [PORT]\n");
      return 1;
    }
  errno = 0;
  long number = strtol(port, &end, 10);
  if (errno != 0 || *port == '\0' || *end != '\0' || number < 1 ||
      number > 65535)
    {
      fprintf(stderr, "telnet: port must be 1..65535\n");
      return 1;
    }
  if (!__atomic_compare_exchange_n(&g_active, &expected, true, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
      fprintf(stderr, "telnet: busy or forcibly interrupted; reset if killed\n");
      return 1;
    }
  g_stop = 0;
  if (tcgetattr(STDIN_FILENO, &original) < 0)
    {
      ret = -errno;
      goto out;
    }
  action.sa_handler = stop_session;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGINT, &action, &old_interrupt) < 0)
    {
      ret = -errno;
      goto out;
    }
  interrupt_set = true;
  if (sigaction(SIGTERM, &action, &old_terminate) < 0)
    {
      ret = -errno;
      goto out;
    }
  terminate_set = true;
  action.sa_handler = SIG_IGN;
  if (sigaction(SIGPIPE, &action, &old_pipe) < 0)
    {
      ret = -errno;
      goto out;
    }
  pipe_set = true;
  session.socket = connect_host(argv[1], port);
  if (session.socket < 0)
    {
      ret = session.socket;
      goto out;
    }
  session.wire = telnet_init(g_options, event_handler, 0, &session);
  if (session.wire == NULL)
    {
      ret = -ENOMEM;
      goto out;
    }
  terminal = original;
  terminal.c_lflag &= ~(ICANON | ECHO | ECHONL);
  terminal.c_iflag &= ~(IXON | IXOFF | ICRNL | INLCR | IGNCR);
  terminal.c_cc[VMIN] = 1;
  terminal.c_cc[VTIME] = 0;
  if (tcsetattr(STDIN_FILENO, TCSANOW, &terminal) < 0)
    {
      ret = -errno;
      goto out;
    }
  terminal_set = true;
  puts("Connected (plaintext). Ctrl+] or Ctrl+C disconnects.");
  fflush(stdout);
  while (!g_stop && session.error == 0)
    {
      struct pollfd descriptors[2] =
        {{STDIN_FILENO, POLLIN, 0}, {session.socket, POLLIN, 0}};
      char buffer[512];
      int ready = poll(descriptors, 2, 1000);
      if (ready < 0)
        {
          if (errno != EINTR)
            {
              ret = -errno;
              break;
            }
          continue;
        }
      if (descriptors[0].revents & (POLLIN | POLLHUP | POLLERR))
        {
          ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
          if (count <= 0)
            {
              ret = count < 0 ? -errno : 0;
              break;
            }
          for (ssize_t i = 0; i < count && !g_stop && session.error == 0; i++)
            {
              if (buffer[i] == 0x1d)
                {
                  g_stop = 1;
                  break;
                }
              if (session.echo)
                {
                  putchar(buffer[i]);
                  fflush(stdout);
                }
              if (buffer[i] == '\r' || buffer[i] == '\n')
                {
                  telnet_send(session.wire, "\r\n", 2);
                }
              else
                {
                  telnet_send(session.wire, buffer + i, 1);
                }
            }
        }
      if (!g_stop &&
          descriptors[1].revents & (POLLIN | POLLHUP | POLLERR))
        {
          ssize_t count = recv(session.socket, buffer, sizeof(buffer), 0);
          if (count > 0)
            {
              telnet_recv(session.wire, buffer, count);
            }
          else if (count == 0)
            {
              break;
            }
          else if (errno != EAGAIN && errno != EINTR)
            {
              ret = -errno;
              break;
            }
        }
    }
  if (session.error != 0)
    {
      ret = session.error;
    }
out:
  if (session.wire != NULL)
    {
      telnet_free(session.wire);
    }
  if (session.socket >= 0)
    {
      close(session.socket);
    }
  if (terminal_set && tcsetattr(STDIN_FILENO, TCSANOW, &original) < 0)
    {
      ret = -errno;
    }
  if (pipe_set && sigaction(SIGPIPE, &old_pipe, NULL) < 0)
    {
      ret = -errno;
    }
  if (terminate_set && sigaction(SIGTERM, &old_terminate, NULL) < 0)
    {
      ret = -errno;
    }
  if (interrupt_set && sigaction(SIGINT, &old_interrupt, NULL) < 0)
    {
      ret = -errno;
    }
  __atomic_store_n(&g_active, false, __ATOMIC_RELEASE);
  if (ret < 0 && !(ret == -EINTR && g_stop))
    {
      fprintf(stderr, "telnet: failed (%d): %s\n", -ret, strerror(-ret));
      return 1;
    }
  puts("\nTelnet disconnected.");
  return 0;
}
