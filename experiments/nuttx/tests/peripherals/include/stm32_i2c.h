#ifndef AZ_TEST_STM32_I2C_H
#define AZ_TEST_STM32_I2C_H
#include <nuttx/i2c/i2c_master.h>
struct i2c_master_s *stm32_i2cbus_initialize(int port);
#endif
