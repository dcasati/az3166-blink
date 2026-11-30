# SPDX-License-Identifier: Apache-2.0
include $(APPDIR)/Make.defs

PROGNAME = crontab cron sshpasswd wifi_join wifi_save wifi_load board telnet wifi_boot wledbtn mqttsensors envdisplay
PRIORITY = 100 100 100 100 100 100 100 100 100 100 100 100
STACKSIZE = 4096 8192 4096 4096 4096 4096 4096 4096 4096 6144 4096 3072
MODULE = $(CONFIG_EXPERIMENT_USERLAND)
CSRCS = cron_schedule.c cron_runtime.c secure_input.c wifi_associate.c
CSRCS += wifi_boot.c wifi_boot_connect.c wifi_errors.c
CSRCS += afterboot.c wled_client.c sensor_json.c

# Pinned MQTT-C, prepared by build.py.  Built here rather than through
# CONFIG_NETUTILS_MQTTC, which also enables the libwebsockets MQTT role.
MQTTC_DIR = $(APPDIR)/netutils/mqttc/MQTT-C
VPATH += $(MQTTC_DIR)/src
CSRCS += mqtt.c mqtt_pal.c
CFLAGS += ${INCDIR_PREFIX}$(MQTTC_DIR)/include
MAINSRC = crontab_main.c cron_main.c sshpasswd_main.c wifi_join_main.c wifi_save_main.c wifi_load_main.c
MAINSRC += board_main.c telnet_main.c wifi_boot_main.c wled_main.c mqtt_main.c
MAINSRC += envdisplay_main.c

include $(APPDIR)/Application.mk
