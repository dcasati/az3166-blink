#include <rtems.h>
#include <rtems/bsd/bsd.h>
#include <rtems/shell.h>
#include <stdint.h>
#include <stdio.h>

#ifndef AZ3166_WITH_IPV4
#error Select the serial or IPv4 trial with build.py
#endif

#if AZ3166_WITH_IPV4
#define AZ3166_TASK_STACK_SIZE 8192
#else
#define AZ3166_TASK_STACK_SIZE 4096
#endif

volatile uint32_t az3166_trial_stage;

size_t rtems_bsd_get_task_stack_size(const char *name)
{
  (void) name;
  return AZ3166_TASK_STACK_SIZE;
}

static void check_status(const char *operation, rtems_status_code status)
{
  if (status != RTEMS_SUCCESSFUL) {
    fprintf(stderr, "%s failed: %s\n", operation, rtems_status_text(status));
    rtems_fatal_error_occurred(status);
  }
}

rtems_task Init(rtems_task_argument argument)
{
  (void) argument;
  az3166_trial_stage = 1;
#if AZ3166_WITH_IPV4
  puts("AZ3166 RTEMS 6.3 + LibBSD: experimental serial/IPv4 baseline");
#else
  puts("AZ3166 RTEMS 6.3 + LibBSD: serial-only baseline, IP disabled");
  puts("Small-memory UMA: bucket caches and per-zone sysctls disabled");
  puts("Unused devctl event queue disabled");
#endif
  puts("No BCM43362 driver: loopback is not Wi-Fi. Shell is not Bash.");
  check_status("LibBSD initialization", rtems_bsd_initialize());
  az3166_trial_stage = 2;
  puts("LibBSD initialization passed");
#if AZ3166_WITH_IPV4
  if (rtems_bsd_ifconfig_lo0() != 0) {
    fputs("Loopback configuration failed\n", stderr);
    rtems_fatal_error_occurred(RTEMS_IO_ERROR);
  }
#endif
  az3166_trial_stage = 3;
  puts("Starting serial shell");
#if AZ3166_WITH_IPV4
  check_status("Serial shell", rtems_shell_init(
    "SHLL", AZ3166_TASK_STACK_SIZE, 120, "/dev/console", false, false, NULL));
#else
  rtems_shell_env_t shell = rtems_global_shell_env;
  rtems_task_priority old_priority;
  shell.taskname = "SHLL";
  check_status("Shell priority", rtems_task_set_priority(
    RTEMS_SELF, 120, &old_priority));
  if (!rtems_shell_main_loop(&shell)) {
    fputs("Serial shell initialization failed\n", stderr);
    rtems_fatal_error_occurred(RTEMS_UNSATISFIED);
  }
#endif
  rtems_task_exit();
}

#if AZ3166_WITH_IPV4
  #define RTEMS_BSD_CONFIG_DOMAIN_PAGE_MBUFS_SIZE (64 * 1024)
  #define RTEMS_BSD_CONFIG_DOMAIN_BIO_SIZE (16 * 1024)
#else
  #define RTEMS_BSD_CONFIG_DOMAIN_PAGE_MBUFS_SIZE (72 * 1024)
  #define RTEMS_BSD_CONFIG_DOMAIN_BIO_SIZE 1024
#endif
#define RTEMS_BSD_CONFIG_INIT
#include <machine/rtems-bsd-config.h>

#define CONFIGURE_APPLICATION_NEEDS_CLOCK_DRIVER
#define CONFIGURE_APPLICATION_NEEDS_CONSOLE_DRIVER
#if AZ3166_WITH_IPV4
#define CONFIGURE_MAXIMUM_TASKS 16
#define CONFIGURE_INIT_TASK_STACK_SIZE AZ3166_TASK_STACK_SIZE
#else
#define CONFIGURE_MAXIMUM_TASKS 14
#define CONFIGURE_INTERRUPT_STACK_SIZE 2048
#define CONFIGURE_INIT_TASK_STACK_SIZE 6144
#endif
#define CONFIGURE_MAXIMUM_SEMAPHORES 40
#define CONFIGURE_MAXIMUM_TIMERS 4
#define CONFIGURE_MAXIMUM_POSIX_KEYS 4
#define CONFIGURE_MAXIMUM_POSIX_KEY_VALUE_PAIRS 32
#define CONFIGURE_MAXIMUM_FILE_DESCRIPTORS 8
#define CONFIGURE_MAXIMUM_USER_EXTENSIONS 1
#define CONFIGURE_STACK_CHECKER_ENABLED
#define CONFIGURE_UNIFIED_WORK_AREAS
#define CONFIGURE_MICROSECONDS_PER_TICK 1000
#define CONFIGURE_RTEMS_INIT_TASKS_TABLE
#define CONFIGURE_INIT_TASK_INITIAL_MODES RTEMS_DEFAULT_MODES
#define CONFIGURE_INIT
#include <rtems/confdefs.h>

#define CONFIGURE_SHELL_COMMANDS_INIT
#define CONFIGURE_SHELL_COMMAND_LS
#define CONFIGURE_SHELL_COMMAND_CAT
#define CONFIGURE_SHELL_COMMAND_PWD
#define CONFIGURE_SHELL_COMMAND_MKDIR
#define CONFIGURE_SHELL_COMMAND_ECHO
#define CONFIGURE_SHELL_COMMAND_SLEEP
#define CONFIGURE_SHELL_COMMAND_MALLOC_INFO
#define CONFIGURE_SHELL_COMMAND_STACKUSE
#include <rtems/shellconfig.h>
