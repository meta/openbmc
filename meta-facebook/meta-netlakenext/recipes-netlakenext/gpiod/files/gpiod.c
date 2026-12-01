/*
 * Copyright 2015-present Facebook. All Rights Reserved.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <syslog.h>
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <pthread.h>
#include <sys/un.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <openbmc/pal.h>
#include <openbmc/kv.h>
#include <openbmc/obmc-sensors.h>
#include <openbmc/libgpio.h>
#include <facebook/netlakenext_common.h>
#include "esmi_rmi.h"

#define POWER_ON_STR        "on"
#define POWER_OFF_STR       "off"
#define NVME_BIND_PATH "/sys/bus/i2c/drivers/pca954x/bind"
#define NVME_UNBIND_PATH "/sys/bus/i2c/drivers/pca954x/unbind"
#define APML_BIND_PATH "/sys/bus/i2c/drivers/sbtsi/bind"
#define APML_UNBIND_PATH "/sys/bus/i2c/drivers/sbtsi/unbind"
#define PCA954X_BUS_ADDR_WITH_M2_ABC "7-0071"
#define PCA954X_BUS_ADDR_WITH_M2_DE "7-0073"
#define APML_BUS_ADDR "5-004c"
#define POLL_TIMEOUT        -1 /* Forever */
#define ADDC_CMD_INIT "/usr/bin/amd-ras -i"
#define ADDC_CMD "/usr/bin/amd-ras"
#define RAS_FATAL_ERROR (1)

enum GPIO_DETECT {
  INIT = 0,
  IRQ,
};

static volatile bool addc_init_running = false;
static pthread_mutex_t addc_init_lock = PTHREAD_MUTEX_INITIALIZER;

// Thread for gpio timer
static void *
server_power_monitor() {
  uint8_t status = 0;
  uint8_t fru = 1;
  char str[MAX_VALUE_LEN] = {0};

  // Wait power-on.sh finished, then update last power state
  sleep(20);

  while (1) {
    pal_get_server_power(fru, &status);
    if (pal_get_last_pwr_state(fru, str) < 0) {
      str[0] = '\0';
    }
    if (status == SERVER_POWER_ON) {
      if (strncmp(str, POWER_ON_STR, strlen(POWER_ON_STR)) != 0) {
        pal_set_last_pwr_state(fru, POWER_ON_STR);
        syslog(LOG_INFO, "last pwr state updated to on\n");
      }
    } else {
      if (strncmp(str, POWER_OFF_STR, strlen(POWER_OFF_STR)) != 0) {
        pal_set_last_pwr_state(fru, POWER_OFF_STR);
        syslog(LOG_INFO, "last pwr state updated to off\n");
      }
    }
    sleep(1);
  }

  return NULL;
}

static void
cpu_thermal_trip_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  syslog(LOG_CRIT, "FRU: %d CPU Thermal Trip Warning %s\n",
         FRU_SERVER, (curr == GPIO_VALUE_LOW) ? "Assertion" : "Deassertion");
}

static void
cpu_alert_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  int ret = 0;
  uint8_t buf = 0;
  char str[MAX_VALUE_LEN] = {0};

  if (read_sbrmi_ras_status(0, &buf) != OOB_SUCCESS) {
    syslog(LOG_WARNING, "%s: Read SBRMI RAS status failed", __func__);
    return;
  }

  if (!buf)
    return;

  syslog(LOG_CRIT, "%s: Found CPU %serror in SBRMI RAS status register. Value: 0x%x",
                   __func__, (buf == RAS_FATAL_ERROR) ? "fatal " : "", buf);

  ret = kv_get(ADDC_INIT_KV_KEY, str, NULL, KV_FPERSIST);
  if (ret < 0) {
    syslog(LOG_WARNING, "%s: Failed to get ADDC init status in kv", __func__);
    return;
  }

  if (strncmp(str, HIGH_STR, strlen(HIGH_STR)) != 0) {
    syslog(LOG_CRIT, "%s: ADDC init not complete, skip ADDC harvest", __func__);
    return;
  }

  ret = system(ADDC_CMD);
  if (ret == 0) {
    /*
     * Follow AMD recommendation:
     * After ADDC execution, CPU MCU requires time to reset APML.
     * Wait 1 second before monitoring GPIO events and reading SBRMI RAS status registers.
     */
    sleep(1);
    return;
  }

  syslog(LOG_CRIT, "%s: ADDC harvest failed, ret=%d. Do server reset...", __func__, ret);

  ret = pal_set_server_power(FRU_SERVER, SERVER_POWER_RESET);
  if (ret != 0) {
    syslog(LOG_WARNING, "%s: Server reset failed, ret=%d", __func__, ret);
  }
}

static void *
smi_monitor() {
  for (int polling = 0; polling < 90; polling++) {
    if (gpio_get_value_by_shadow("IRQ_SMI_ACTIVE_R_N") == GPIO_VALUE_LOW) {
      sleep(1);
      continue;
    } else {
      return NULL;
    }
  }

  syslog(LOG_CRIT, "FRU: %d SMI stuck low over 90s %s\n", FRU_SERVER,
  "Assertion");
  return NULL;
}

static void
smi_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  pthread_t tid_smi_monitor;

  if (curr == GPIO_VALUE_LOW) {
    if (pthread_create(&tid_smi_monitor, NULL, smi_monitor, NULL) == 0) {
      pthread_detach(tid_smi_monitor);
    }
  }
}

static void
dimm_hot_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  syslog(LOG_CRIT, "FRU: %d DIMM Hot Warning %s\n",
         FRU_SERVER, (curr == GPIO_VALUE_LOW) ? "Assertion" : "Deassertion");
}

static void
vr_hot_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  uint8_t reg_value = 0;
  bool assertion = false;

  if (last == GPIO_VALUE_HIGH && curr == GPIO_VALUE_LOW) {
      assertion = true;
  } else if (last == GPIO_VALUE_LOW && curr == GPIO_VALUE_HIGH) {
      assertion = false;
  } else {
      return;
  }

  syslog(LOG_CRIT, "FRU: %d VR Hot/OC Warning %s",
                    FRU_SERVER, assertion ? "Assertion" : "Deassertion");

  if (netlakenext_get_cpld_data(CPLD_BUS_2, CPLD_ADDR_BUS_2, CPLD_VR_OCP_LATCH_REG, &reg_value)) {
    syslog(LOG_ERR, "CPLD: Failed to read CPLD_VR_OCP_LATCH_REG register");
    return;
  }

  const uint8_t both_ocp_bits_mask = CPLD_VR_OCP_LATCH_PVDDCR_PVDDCRSOC_BIT | CPLD_VR_OCP_LATCH_PVDD_MISC_BIT;
  const uint8_t active_ocp = (~reg_value) & both_ocp_bits_mask;

  if (!assertion) {
    if (active_ocp == both_ocp_bits_mask) {
      syslog(LOG_WARNING, "CPLD: clear PVDDCR_PVDDCRSOC and PVDD_MISC OCP Warning");
    } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDDCR_PVDDCRSOC_BIT) {
      syslog(LOG_WARNING, "CPLD: clear PVDDCR_PVDDCRSOC OCP Warning");
    } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDD_MISC_BIT) {
      syslog(LOG_WARNING, "CPLD: clear PVDD_MISC OCP Warning");
    }
    /* CPLD_VR_OCP_LATCH_REG is W1C: write 1 to clear the OCP latch bits. */
    if (netlakenext_common_i2c_transfer(CPLD_BUS_2, CPLD_ADDR_BUS_2,
            (uint8_t[]){CPLD_VR_OCP_LATCH_REG, both_ocp_bits_mask}, 2, NULL, 0)) {
      syslog(LOG_ERR, "CPLD: Failed to clear VR OCP latch");
    }
    return;
  }

  const bool fwupd = pal_is_fw_update_ongoing(FRU_SERVER);

  if (active_ocp == both_ocp_bits_mask) {
    syslog(LOG_CRIT, "CPLD: detect PVDDCR_PVDDCRSOC and PVDD_MISC OCP Warning");
  } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDDCR_PVDDCRSOC_BIT) {
    syslog(LOG_CRIT, "CPLD: detect PVDDCR_PVDDCRSOC OCP Warning");
  } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDD_MISC_BIT) {
    syslog(LOG_CRIT, "CPLD: detect PVDD_MISC OCP Warning");
  } else {
    syslog(LOG_CRIT, "CPLD: VR Hot/OC asserted but no VR OCP Warning detected");
  }

  if (fwupd) {
    syslog(LOG_CRIT, "VR: skip VR dump due to fw update ongoing");
    return;
  }

  if (active_ocp == both_ocp_bits_mask) {
    netlakenext_vr_dump();
  } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDDCR_PVDDCRSOC_BIT) {
    netlakenext_vr_dump_single(VR_PVDDCR_ADDR);
  } else if (active_ocp & CPLD_VR_OCP_LATCH_PVDD_MISC_BIT) {
    netlakenext_vr_dump_single(VR_PVDD_MISC_ADDR);
  } else {
    netlakenext_vr_dump();
  }
}

static void
cpu_throttle_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  syslog(LOG_CRIT, "FRU: %d CPU Throttle Warning %s\n",
         FRU_SERVER, (curr == GPIO_VALUE_LOW) ? "Assertion" : "Deassertion");
}

static void
uart_button_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  gpio_desc_t *gpio;
  gpio_value_t val;

  gpio = gpio_open_by_shadow("UART_BMC_MUX_CTRL");
  if (gpio == NULL) {
     syslog(LOG_WARNING, "%s() Open GPIO UART_BMC_MUX_CTRL failed\n", __func__);
     return;
  }

  if (gpio_get_value(gpio, &val))  {
    syslog(LOG_WARNING, "%s() gpio_get_value_by_shadow failed\n", __func__);
    goto gpio_exit;
  }

  if (gpio_set_value(gpio, !val)) {
    syslog(LOG_WARNING, "%s() gpio_set_value failed\n", __func__);
    goto gpio_exit;
  }

gpio_exit:
    gpio_close(gpio);
}

static void
power_button_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  gpio_desc_t *gpio;

  gpio = gpio_open_by_shadow("PWR_BTN_COME_R_N");
  if (gpio == NULL) {
     syslog(LOG_WARNING, "%s() Open GPIO PWR_BTN_COME_R_N failed\n", __func__);
     return;
  }

  if (gpio_set_value(gpio, curr) != 0) {
    syslog(LOG_WARNING, "%s() gpio_set_value failed\n", __func__);
    goto gpio_exit;
  }

gpio_exit:
    gpio_close(gpio);
}

static void
reset_button_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  gpio_desc_t *uart_mux_gpio, *reset_button_gpio;
  gpio_value_t val;

  uart_mux_gpio = gpio_open_by_shadow("UART_BMC_MUX_CTRL");
  if (uart_mux_gpio == NULL) {
    syslog(LOG_WARNING, "%s() Open GPIO UART_BMC_MUX_CTRL failed\n", __func__);
  } else {
    if (gpio_get_value(uart_mux_gpio, &val) != 0) {
      syslog(LOG_WARNING, "%s() gpio_get_value_by_shadow failed\n", __func__);
    } else {
      if (val == GPIO_VALUE_LOW) {
        if (run_command("reboot") < 0) {
          syslog(LOG_ERR, "%s() Failed to do bmc power reset\n", __func__);
        }
      } else {
        reset_button_gpio = gpio_open_by_shadow("RST_BTN_COME_R_N");
        if (reset_button_gpio == NULL) {
           syslog(LOG_WARNING, "%s() Open GPIO RST_BTN_COME_R_N failed\n", __func__);
        } else {
          if (gpio_set_value(reset_button_gpio, curr) != 0) {
            syslog(LOG_WARNING, "%s() gpio_set_value failed\n", __func__);
          }
          gpio_close(reset_button_gpio);
        }
      }
    }
    gpio_close(uart_mux_gpio);
  }
}

static void
set_nvme_probe_status(gpio_value_t value, uint8_t gpio_change) {
  kv_set(PWR_GOOD_KV_KEY, (value == GPIO_VALUE_HIGH) ? HIGH_STR : LOW_STR, 0, 0);
  FILE *fp;
  int rc = 0;

  if (value == GPIO_VALUE_HIGH) {
    if (gpio_change == IRQ) {
      syslog(LOG_CRIT, "FRU: %d, Server is powered on", FRU_SERVER);
    }

    fp = fopen((char*)NVME_BIND_PATH, "w");
    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", NVME_BIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)PCA954X_BUS_ADDR_WITH_M2_ABC, fp);
    fclose(fp);
    if (rc < 0) {
      syslog(LOG_WARNING, "%s() m2 bind failed\n", __func__);
    }

    fp = fopen((char*)NVME_BIND_PATH, "w");
    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", NVME_BIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)PCA954X_BUS_ADDR_WITH_M2_DE, fp);
    fclose(fp);
    if (rc < 0) {
      syslog(LOG_WARNING, "%s() m2 bind failed\n", __func__);
    }
  } else {
    if (gpio_change == IRQ) {
      syslog(LOG_CRIT, "FRU: %d, Server is powered off", FRU_SERVER);
    }

    fp = fopen((char*)NVME_UNBIND_PATH, "w");
    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", NVME_UNBIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)PCA954X_BUS_ADDR_WITH_M2_ABC, fp);
    fclose(fp);
    if (rc < 0) {
      syslog(LOG_WARNING, "%s() m2 unbind failed\n", __func__);
    }

    fp = fopen((char*)NVME_UNBIND_PATH, "w");
    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", NVME_UNBIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)PCA954X_BUS_ADDR_WITH_M2_DE, fp);
    fclose(fp);
    if (rc < 0) {
      syslog(LOG_WARNING, "%s() m2 unbind failed\n", __func__);
    }
  }
}

static void
power_good_status_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  set_nvme_probe_status(curr, IRQ);
}

static void
power_good_status_init(gpiopoll_pin_t *gp, gpio_value_t value) {
  set_nvme_probe_status(value, INIT);
}

static void *
addc_init_handler() {
  int ret = 0;

  syslog(LOG_CRIT, "%s: ADDC init started", __func__);

  ret = system(ADDC_CMD_INIT);

  pthread_mutex_lock(&addc_init_lock);

  addc_init_running = false;
  if (ret != 0) {
    syslog(LOG_CRIT, "%s: ADDC init failed, ret=%d", __func__, ret);
  } else {
    ret = kv_set(ADDC_INIT_KV_KEY, HIGH_STR, 0, KV_FPERSIST);
    if (ret < 0) {
      syslog(LOG_WARNING, "%s: ADDC init succeeded, but failed to set ADDC init status in kv", __func__);
    } else {
      syslog(LOG_CRIT, "%s: ADDC init succeeded", __func__);
    }
  }

  pthread_mutex_unlock(&addc_init_lock);

  return NULL;
}

static void
addc_init() {
  int ret = 0;
  char str[MAX_VALUE_LEN] = {0};
  pthread_t tid_addc_init_handler;

  pthread_mutex_lock(&addc_init_lock);

  ret = kv_get(ADDC_INIT_KV_KEY, str, NULL, KV_FPERSIST);
  if (ret < 0) {
    syslog(LOG_WARNING, "%s: Failed to get addc init status in kv", __func__);
    pthread_mutex_unlock(&addc_init_lock);
    return;
  }
  if (strncmp(str, LOW_STR, strlen(LOW_STR)) != 0) {
    pthread_mutex_unlock(&addc_init_lock);
    return;
  }

  if (addc_init_running) {
    pthread_mutex_unlock(&addc_init_lock);
    return;
  }
  addc_init_running = true;

  pthread_mutex_unlock(&addc_init_lock);

  if (pthread_create(&tid_addc_init_handler, NULL, addc_init_handler, NULL) == 0) {
    pthread_detach(tid_addc_init_handler);
  } else {
    syslog(LOG_ERR, "%s: Failed to create addc_init_handler thread", __func__);
    pthread_mutex_lock(&addc_init_lock);
    addc_init_running = false;
    pthread_mutex_unlock(&addc_init_lock);
  }

  return;
}

static void
set_apml_probe_status(gpio_value_t value, uint8_t gpio_change) {
  kv_set(POST_CMPLT_KV_KEY, (value == GPIO_VALUE_HIGH) ? HIGH_STR : LOW_STR, 0, 0);
  FILE *fp;
  int rc = 0;

  if (value == GPIO_VALUE_LOW) {
    if (gpio_change == IRQ) {
      syslog(LOG_CRIT, "FRU: %d, Post complete", FRU_SERVER);
    }

    fp = fopen((char*)APML_BIND_PATH, "w");
    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", APML_BIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)APML_BUS_ADDR, fp);
    fclose(fp);

    if (rc < 0) {
      syslog(LOG_WARNING, "%s() apml driver bind failed\n", __func__);
    }

    addc_init();
    sensors_reinit();
    pal_dimm_init();
  } else {
    syslog(LOG_WARNING, "FRU: %d, Post complete gpio de-assert to high", FRU_SERVER);
    fp = fopen((char*)APML_UNBIND_PATH, "w");

    if (fp == NULL) {
      syslog(LOG_INFO, "failed to open device for write %s error: %s", APML_UNBIND_PATH, strerror(errno));
      return;
    }

    rc = fputs((char*)APML_BUS_ADDR, fp);
    fclose(fp);

    if (rc < 0) {
      syslog(LOG_WARNING, "%s() apml driver unbind failed\n", __func__);
    }
  }
}

static void
post_complete_status_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  set_apml_probe_status(curr, IRQ);
}

static void
post_complete_status_init(gpiopoll_pin_t *gp, gpio_value_t value) {
  set_apml_probe_status(value, INIT);
}

// thread for display post code led
static void *
post_code_led_handler() {
  uint8_t buffer[MAX_VALUE_LEN] = {0};
  size_t len = 0;
  int res = 0;
  bool is_failed = false;

  while (true) {
    res = pal_get_80port_record(FRU_SERVER, buffer, MAX_VALUE_LEN, &len);

    if ((res < 0)&& (is_failed == false)) {
      syslog(LOG_WARNING, "%s Fail to read pcc file \n", __func__);
      is_failed = true;
    } else if (res == 0) {
      is_failed = false;
    } else {
      syslog(LOG_WARNING, "%s Fail to Unknown status \n", __func__);
    }

    sleep(1);
  }

  return NULL;
}

static int8_t
set_debug_present_routing(gpio_value_t value) {
  int ret = 0;
  if (value == GPIO_VALUE_HIGH) {
      ret = pal_set_uart_routing(DEBUG_CARD_ABSENT);
  }
  else {
      ret = pal_set_uart_routing(DEBUG_CARD_PRESENT);
  }
  if (ret < 0)
  {
    syslog(LOG_ERR, "%s() Failed to set debug present routing\n", __func__);
  }
  return 0;
}

static void
debug_present_handler(gpiopoll_pin_t *desc, gpio_value_t last, gpio_value_t curr) {
  set_debug_present_routing(curr);
}

static void
debug_present_init(gpiopoll_pin_t *gp, gpio_value_t value) {
  set_debug_present_routing(value);
}

// GPIO table
static struct
gpiopoll_config g_gpios[] = {
  // shadow, description, edge, handler, oneshot
  {"FM_THERMTRIP_R_N",                "GPIOF3",   GPIO_EDGE_BOTH,     cpu_thermal_trip_handler,  NULL},
  {"PWRGD_PCH_R_PWROK",               "GPIOF4",   GPIO_EDGE_BOTH,     power_good_status_handler, power_good_status_init},
  {"UART_CH_SELECT",                  "GPIOG0",   GPIO_EDGE_FALLING,  uart_button_handler,       NULL},
  {"OCP_DEBUG_PRSNT_N",               "GPIOG2",   GPIO_EDGE_BOTH,     debug_present_handler,     debug_present_init},
  {"IRQ_SMI_ACTIVE_R_N",              "GPIOH0",   GPIO_EDGE_FALLING,  smi_handler,               NULL},
  {"FM_BIOS_POST_CMPLT_R_N",          "GPIOH2",   GPIO_EDGE_BOTH,     post_complete_status_handler, post_complete_status_init},
  {"IRQ_PVCCIN_CPU_VRHOT_LVC3_R_N",   "GPIOH3",   GPIO_EDGE_BOTH,     vr_hot_handler,            NULL},
  {"CPU_ALERT_BMC_N",                 "GPIOM3",   GPIO_EDGE_FALLING,  cpu_alert_handler,           NULL},
  {"RST_BTN_N",                       "GPIOP2",   GPIO_EDGE_BOTH,     reset_button_handler,      NULL},
  {"PWR_BTN_N",                       "GPIOP4",   GPIO_EDGE_BOTH,     power_button_handler,      NULL},
  {"FM_CPU_PROCHOT_LATCH_LVT3_R_N",   "GPIOV3",   GPIO_EDGE_BOTH,     cpu_throttle_handler,      NULL},
  {"H_MEMHOT_OUT_FET_R_N",            "GPIOY2",   GPIO_EDGE_BOTH,     dimm_hot_handler,          NULL},
};

int
init_kv_value(char* key, char* shadow_name) {
  int ret = -1;
  gpio_desc_t *gpio;
  gpio_value_t val;

  if (key == NULL) {
    syslog(LOG_ERR, "%s: invalid parameter: key is NULL", __func__);
    return -1;
  }

  if (shadow_name == NULL) {
    syslog(LOG_ERR, "%s: invalid parameter: shadow_name is NULL", __func__);
    return -1;
  }

  kv_set(key, "NA", 0, 0);

  gpio = gpio_open_by_shadow(shadow_name);
  if (!gpio) {
    syslog(LOG_WARNING, "%s() gpio_open_by_shadow fail!\n", __func__);
    return -1;
  }

  if (gpio_get_value(gpio, &val) == 0)  {
    ret = 0;
    kv_set(key, (val == GPIO_VALUE_HIGH) ? HIGH_STR : LOW_STR, 0, 0);
  } else {
    syslog(LOG_WARNING, "%s() gpio_get_value fail\n", __func__);
  }

  gpio_close(gpio);
  return ret;
}

int
main(int argc, char **argv) {
  int rc, pid_file;
  pthread_t tid_server_power_monitor;
  pthread_t tid_post_code_led_handler;
  gpiopoll_desc_t *polldesc;

  pid_file = open("/var/run/gpiod.pid", O_CREAT | O_RDWR, 0666);
  rc = flock(pid_file, LOCK_EX | LOCK_NB);
  if(rc) {
    if(EWOULDBLOCK == errno) {
      syslog(LOG_ERR, "Another gpiod instance is running...\n");
      exit(-1);
    }
  } else {

    openlog("gpiod", LOG_CONS, LOG_DAEMON);
    syslog(LOG_INFO, "gpiod: daemon started");

    //Create thread for server power monitor check
    if (pthread_create(&tid_server_power_monitor, NULL, server_power_monitor, NULL) < 0) {
      syslog(LOG_WARNING, "pthread_create for platform_reset_filter_handler\n");
    }

    if (init_kv_value(PWR_GOOD_KV_KEY, "PWRGD_PCH_R_PWROK") < 0) {
        syslog(LOG_WARNING, "%s set up kv power good failed!\n", __func__);
    }
    if (init_kv_value(POST_CMPLT_KV_KEY, "FM_BIOS_POST_CMPLT_R_N") < 0) {
        syslog(LOG_WARNING, "%s set up kv post complete failed!\n", __func__);
    }
    if (pthread_create(&tid_post_code_led_handler, NULL, post_code_led_handler, NULL) < 0) {
      syslog(LOG_WARNING, "pthread_create for post_code_led_handler\n");
    }
  }

  polldesc = gpio_poll_open(g_gpios, sizeof(g_gpios)/sizeof(g_gpios[0]));
  if (!polldesc) {
    syslog(LOG_CRIT, "FRU: %d Cannot start poll operation on GPIOs", FRU_SERVER);
  } else {
    if (gpio_poll(polldesc, POLL_TIMEOUT)) {
      syslog(LOG_CRIT, "FRU: %d Poll returned error", FRU_SERVER);
    }
    gpio_poll_close(polldesc);
  }

  return 0;
}

