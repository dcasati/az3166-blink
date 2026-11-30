#ifndef AZ_TEST_I2C_H
#define AZ_TEST_I2C_H
#include <stdint.h>
#include <sys/types.h>
#define I2C_M_READ 1
struct i2c_master_s { int port; };
struct i2c_msg_s
{
  uint32_t frequency;
  uint16_t addr;
  uint16_t flags;
  uint8_t *buffer;
  ssize_t length;
};
int mock_i2c_transfer(struct i2c_master_s *, struct i2c_msg_s *, int);
#define I2C_TRANSFER mock_i2c_transfer
#endif
