/* SPDX-License-Identifier: Apache-2.0 */
#include "peripheral_driver.h"
#include "font7x13.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>

/* Upstream pinned NuttX font: row-oriented 5x8 glyphs, no external storage. */
#include "nxfonts_mono5x8.h"

#define GLYPH(n) NXFONT_BITMAP_##n
static const uint8_t g_font[][8] =
{
  GLYPH(33), GLYPH(34), GLYPH(35), GLYPH(36), GLYPH(37), GLYPH(38),
  GLYPH(39), GLYPH(40), GLYPH(41), GLYPH(42), GLYPH(43), GLYPH(44),
  GLYPH(45), GLYPH(46), GLYPH(47), GLYPH(48), GLYPH(49), GLYPH(50),
  GLYPH(51), GLYPH(52), GLYPH(53), GLYPH(54), GLYPH(55), GLYPH(56),
  GLYPH(57), GLYPH(58), GLYPH(59), GLYPH(60), GLYPH(61), GLYPH(62),
  GLYPH(63), GLYPH(64), GLYPH(65), GLYPH(66), GLYPH(67), GLYPH(68),
  GLYPH(69), GLYPH(70), GLYPH(71), GLYPH(72), GLYPH(73), GLYPH(74),
  GLYPH(75), GLYPH(76), GLYPH(77), GLYPH(78), GLYPH(79), GLYPH(80),
  GLYPH(81), GLYPH(82), GLYPH(83), GLYPH(84), GLYPH(85), GLYPH(86),
  GLYPH(87), GLYPH(88), GLYPH(89), GLYPH(90), GLYPH(91), GLYPH(92),
  GLYPH(93), GLYPH(94), GLYPH(95), GLYPH(96), GLYPH(97), GLYPH(98),
  GLYPH(99), GLYPH(100), GLYPH(101), GLYPH(102), GLYPH(103), GLYPH(104),
  GLYPH(105), GLYPH(106), GLYPH(107), GLYPH(108), GLYPH(109), GLYPH(110),
  GLYPH(111), GLYPH(112), GLYPH(113), GLYPH(114), GLYPH(115), GLYPH(116),
  GLYPH(117), GLYPH(118), GLYPH(119), GLYPH(120), GLYPH(121), GLYPH(122),
  GLYPH(123), GLYPH(124), GLYPH(125), GLYPH(126)
};
#undef GLYPH

static int write_reg(const struct az3166_peripheral_io *io, uint8_t address,
                     uint8_t reg, uint8_t value)
{
  const uint8_t data[2] = {reg, value};
  return io->write(address, data, sizeof(data));
}

static int identify(const struct az3166_peripheral_io *io, uint8_t address,
                    uint8_t reg, uint8_t expected)
{
  uint8_t id;
  int ret = io->read(address, reg, &id, 1);
  return ret < 0 ? ret : (id == expected ? 0 : -ENODEV);
}

static int wait_ready(const struct az3166_peripheral_io *io, uint8_t address,
                      uint8_t reg, uint8_t mask)
{
  uint8_t status;
  int ret;

  /* At most 500 ms of conversion waits; each bus operation also has a timeout. */
  for (unsigned int i = 0; i < 50; i++)
    {
      ret = io->read(address, reg, &status, 1);
      if (ret < 0 || (status & mask) == mask)
        {
          return ret;
        }
      ret = io->sleep(10000);
      if (ret < 0)
        {
          return ret;
        }
    }
  return -ETIMEDOUT;
}

static int16_t signed16(const uint8_t *data)
{
  uint16_t value = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
  return value < 32768 ? (int16_t)value : (int16_t)((int32_t)value - 65536);
}

static int finish(int result, int cleanup)
{
  return result < 0 ? result : cleanup;
}

static int read_hts221(const struct az3166_peripheral_io *io, int32_t *out)
{
  uint8_t calibration[16];
  uint8_t raw[4];
  int t0;
  int t1;
  int h0raw;
  int h1raw;
  int t0raw;
  int t1raw;
  int64_t temperature;
  int64_t humidity;
  int ret = identify(io, 0x5f, 0x0f, 0xbc);

  if (ret < 0)
    {
      return ret;
    }
  ret = io->read(0x5f, 0xb0, calibration, sizeof(calibration));
  if (ret < 0)
    {
      return ret;
    }
  t0 = calibration[2] | ((calibration[5] & 3) << 8);
  t1 = calibration[3] | ((calibration[5] & 12) << 6);
  h0raw = signed16(calibration + 6);
  h1raw = signed16(calibration + 10);
  t0raw = signed16(calibration + 12);
  t1raw = signed16(calibration + 14);
  if (t0 >= t1 || calibration[0] >= calibration[1] ||
      calibration[1] > 200 || h0raw == h1raw || t0raw == t1raw)
    {
      return -ERANGE;
    }

  ret = write_reg(io, 0x5f, 0x20, 0x84); /* Power on, BDU, one-shot. */
  if (ret >= 0)
    {
      ret = io->read(0x5f, 0xa8, raw, sizeof(raw)); /* Drain stale data. */
    }
  if (ret >= 0)
    {
      ret = write_reg(io, 0x5f, 0x21, 1);
    }
  if (ret >= 0)
    {
      ret = wait_ready(io, 0x5f, 0x27, 3);
    }
  if (ret >= 0)
    {
      ret = io->read(0x5f, 0xa8, raw, sizeof(raw));
    }
  if (ret >= 0)
    {
      temperature = t0 * 125 + (int64_t)(signed16(raw + 2) - t0raw) *
                    (t1 - t0) * 125 / (t1raw - t0raw);
      humidity = calibration[0] * 500 +
                 (int64_t)(signed16(raw) - h0raw) *
                 (calibration[1] - calibration[0]) * 500 / (h1raw - h0raw);
      if (temperature < -40000 || temperature > 120000 ||
          humidity < 0 || humidity > 100000)
        {
          ret = -ERANGE;
        }
      else
        {
          out[0] = temperature;
          out[1] = humidity;
        }
    }
  return finish(ret, write_reg(io, 0x5f, 0x20, 0));
}

static int read_lps22hb(const struct az3166_peripheral_io *io, int32_t *out)
{
  uint8_t raw[5];
  uint32_t pressure;
  /* The Arduino SDK's LPS22HB header has a stale LPS25H ID (0xbd).
   * ST's LPS22HB register definition requires 0xb1 for this register map.
   */
  int ret = identify(io, 0x5c, 0x0f, 0xb1);

  if (ret < 0)
    {
      return ret;
    }
  ret = write_reg(io, 0x5c, 0x10, 2); /* BDU, power-down ODR. */
  if (ret >= 0)
    {
      ret = write_reg(io, 0x5c, 0x11, 0x10); /* Auto-increment. */
    }
  if (ret >= 0)
    {
      ret = io->read(0x5c, 0x28, raw, sizeof(raw)); /* Drain stale data. */
    }
  if (ret >= 0)
    {
      ret = write_reg(io, 0x5c, 0x11, 0x11); /* Auto-increment + one-shot. */
    }
  if (ret >= 0)
    {
      ret = wait_ready(io, 0x5c, 0x27, 3);
    }
  if (ret >= 0)
    {
      ret = io->read(0x5c, 0x28, raw, sizeof(raw));
    }
  if (ret >= 0)
    {
      pressure = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8) |
                 ((uint32_t)raw[2] << 16);
      if (pressure == 0 || pressure > 1260 * 4096 ||
          signed16(raw + 3) < -4000 || signed16(raw + 3) > 8500)
        {
          ret = -ERANGE;
        }
      else
        {
          out[0] = (int64_t)pressure * 100000 / 4096; /* milli-Pa */
          out[1] = signed16(raw + 3) * 10; /* milli-degrees C */
        }
    }
  return finish(ret, write_reg(io, 0x5c, 0x10, 0));
}

static int read_lsm6dsl(const struct az3166_peripheral_io *io, int32_t *out)
{
  uint8_t raw[12];
  int cleanup;
  int ret = identify(io, 0x6a, 0x0f, 0x6a);

  if (ret < 0)
    {
      return ret;
    }
  ret = write_reg(io, 0x6a, 0x12, 0x44); /* BDU + IF_INC. */
  if (ret >= 0)
    {
      ret = io->read(0x6a, 0x22, raw, sizeof(raw)); /* Drain stale data. */
    }
  if (ret >= 0)
    {
      ret = write_reg(io, 0x6a, 0x10, 0x40); /* 104 Hz, +/-2 g. */
    }
  if (ret >= 0)
    {
      ret = write_reg(io, 0x6a, 0x11, 0x40); /* 104 Hz, +/-245 dps. */
    }
  if (ret >= 0)
    {
      ret = wait_ready(io, 0x6a, 0x1e, 3);
    }
  if (ret >= 0)
    {
      ret = io->read(0x6a, 0x22, raw, sizeof(raw));
    }
  if (ret >= 0)
    {
      for (unsigned int i = 0; i < 3; i++)
        {
          out[i] = signed16(raw + 6 + i * 2) * 61; /* micro-g */
          out[i + 3] = signed16(raw + i * 2) * 8750; /* micro-dps */
        }
    }
  cleanup = write_reg(io, 0x6a, 0x10, 0);
  cleanup = finish(cleanup, write_reg(io, 0x6a, 0x11, 0));
  return finish(ret, cleanup);
}

static int read_lis2mdl(const struct az3166_peripheral_io *io, int32_t *out)
{
  uint8_t raw[6];
  int ret = identify(io, 0x1e, 0x4f, 0x40);

  if (ret < 0)
    {
      return ret;
    }
  ret = write_reg(io, 0x1e, 0x62, 0x10); /* BDU, no interrupts. */
  if (ret >= 0)
    {
      ret = write_reg(io, 0x1e, 0x61, 0); /* No host-specific offset/filter. */
    }
  if (ret >= 0)
    {
      ret = io->read(0x1e, 0x68, raw, sizeof(raw)); /* Drain stale data. */
    }
  if (ret >= 0)
    {
      ret = write_reg(io, 0x1e, 0x60, 0x81); /* Temperature-compensated single. */
    }
  if (ret >= 0)
    {
      ret = wait_ready(io, 0x1e, 0x67, 8);
    }
  if (ret >= 0)
    {
      ret = io->read(0x1e, 0x68, raw, sizeof(raw));
    }
  if (ret >= 0)
    {
      for (unsigned int i = 0; i < 3; i++)
        {
          out[i] = signed16(raw + i * 2) * 150; /* nT: 1.5 mGauss/LSB */
        }
    }
  return finish(ret, write_reg(io, 0x1e, 0x60, 0x82)); /* Power-down. */
}

static int screen_row(const struct az3166_peripheral_io *io, unsigned int row,
                      const char *text)
{
  uint8_t pixels[129] = {0x40};
  /* SDK OLED_Set_Pos uses page addressing and a one-column offset. */
  const uint8_t position[] = {0, 0xb0 | row, 0x10, 0x01};
  int ret;

  for (unsigned int i = 0; text[i] != '\0'; i++)
    {
      unsigned char ch = text[i];
      if (ch == ' ')
        {
          continue;
        }
      for (unsigned int x = 0; x < 5; x++)
        {
          for (unsigned int y = 0; y < 8; y++)
            {
              if (g_font[ch - 33][y] & (0x80 >> x))
                {
                  pixels[1 + i * 6 + x] |= 1 << y;
                }
            }
        }
    }
  ret = io->write(0x3c, position, sizeof(position));
  return ret < 0 ? ret : io->write(0x3c, pixels, sizeof(pixels));
}

/* Double-size glyphs: each font pixel becomes a 2x2 block, 12-pixel pitch.
 * Large row N occupies OLED pages 2N (glyph rows 0-3) and 2N+1 (rows 4-7).
 */
static int screen_large_row(const struct az3166_peripheral_io *io,
                            unsigned int row, const char *text)
{
  int ret = 0;

  for (unsigned int half = 0; ret >= 0 && half < 2; half++)
    {
      uint8_t pixels[129] = {0x40};
      const uint8_t position[] = {0, 0xb0 | (row * 2 + half), 0x10, 0x01};

      for (unsigned int i = 0; text[i] != '\0'; i++)
        {
          unsigned char ch = text[i];
          if (ch == ' ')
            {
              continue;
            }
          for (unsigned int x = 0; x < 5; x++)
            {
              uint8_t column = 0;
              for (unsigned int y = 0; y < 4; y++)
                {
                  if (g_font[ch - 33][half * 4 + y] & (0x80 >> x))
                    {
                      column |= 3 << (y * 2);
                    }
                }
              pixels[1 + i * 12 + x * 2] = column;
              pixels[2 + i * 12 + x * 2] = column;
            }
        }
      ret = io->write(0x3c, position, sizeof(position));
      if (ret >= 0)
        {
          ret = io->write(0x3c, pixels, sizeof(pixels));
        }
    }
  return ret;
}

/* 7x13 glyphs in a 16-pixel row (pages 2N and 2N+1), one blank pixel above.
 * Medium row N covers the same pages as large row N.
 */
static int screen_medium_row(const struct az3166_peripheral_io *io,
                             unsigned int row, const char *text)
{
  int ret = 0;

  for (unsigned int half = 0; ret >= 0 && half < 2; half++)
    {
      uint8_t pixels[129] = {0x40};
      const uint8_t position[] = {0, 0xb0 | (row * 2 + half), 0x10, 0x01};

      for (unsigned int i = 0; text[i] != '\0'; i++)
        {
          unsigned char ch = text[i];
          if (ch == ' ')
            {
              continue;
            }
          for (unsigned int x = 0; x < 7; x++)
            {
              uint8_t column = 0;
              for (unsigned int bit = 0; bit < 8; bit++)
                {
                  int y = (int)(half * 8 + bit) - 1;
                  if (y >= 0 && y < 13 &&
                      (az3166_font7x13[ch - 33][y] & (0x80 >> x)))
                    {
                      column |= 1 << bit;
                    }
                }
              pixels[1 + i * 7 + x] = column;
            }
        }
      ret = io->write(0x3c, position, sizeof(position));
      if (ret >= 0)
        {
          ret = io->write(0x3c, pixels, sizeof(pixels));
        }
    }
  return ret;
}

int az3166_screen_blank(const struct az3166_peripheral_io *io)
{
  /* VGM128064 SDK calls this ssd1106; SSD1306-compatible command sequence.
   * Do not assert an unreadable silicon ID. Keep the panel off until text.
   */
  static const uint8_t init[] =
  {
    0, 0xae, 0x00, 0x10, 0x40, 0x81, 0xcf, 0xa1, 0xc8, 0xa6,
    0xa8, 0x3f, 0xd3, 0, 0xd5, 0x80, 0xd9, 0xf1, 0xda, 0x12,
    0xdb, 0x40, 0x20, 2, 0x8d, 0x14, 0xa4, 0xa6
  };
  int ret = io->write(0x3c, init, sizeof(init));
  for (unsigned int row = 0; ret >= 0 && row < AZ3166_SCREEN_ROWS; row++)
    {
      ret = screen_row(io, row, "");
    }
  return ret;
}

int az3166_peripheral_validate(const struct az3166_peripheral *request)
{
  if (request == NULL)
    {
      return -EINVAL;
    }
  switch (request->operation)
    {
      case AZ3166_LED:
        return request->target < AZ3166_LED_COUNT && request->value <= 1 ?
               0 : -EINVAL;
      case AZ3166_SCREEN_CLEAR:
        return 0;
      case AZ3166_SCREEN_TEXT:
      case AZ3166_SCREEN_LARGE:
      case AZ3166_SCREEN_MEDIUM:
        {
          size_t columns = AZ3166_SCREEN_COLUMNS;
          unsigned int rows = AZ3166_SCREEN_ROWS;

          if (request->operation == AZ3166_SCREEN_LARGE)
            {
              columns = AZ3166_SCREEN_LARGE_COLUMNS;
              rows = AZ3166_SCREEN_LARGE_ROWS;
            }
          else if (request->operation == AZ3166_SCREEN_MEDIUM)
            {
              columns = AZ3166_SCREEN_MEDIUM_COLUMNS;
              rows = AZ3166_SCREEN_MEDIUM_ROWS;
            }
          if (request->value >= rows)
            {
              return -EINVAL;
            }
          for (size_t i = 0; i < sizeof(request->text); i++)
            {
              unsigned char ch = request->text[i];
              if (ch == '\0')
                {
                  return 0;
                }
              if (ch < 32 || ch > 126)
                {
                  return -EINVAL;
                }
              if (i >= columns)
                {
                  return -E2BIG;
                }
            }
          return -E2BIG;
        }
      case AZ3166_BUTTONS:
        return request->target == 0 ? 0 : -EINVAL;
      case AZ3166_SENSOR:
        return request->target < AZ3166_SENSOR_COUNT ? 0 : -EINVAL;
      default:
        return -EINVAL;
    }
}

int az3166_peripheral_run(const struct az3166_peripheral_io *io,
                         struct az3166_peripheral *request)
{
  int32_t reading[6] = {0};
  int ret = az3166_peripheral_validate(request);
  if (ret < 0)
    {
      return ret;
    }
  memset(request->reading, 0, sizeof(request->reading));
  switch (request->operation)
    {
      case AZ3166_LED:
        return io->led(request->target, request->value);
      case AZ3166_SCREEN_CLEAR:
        return az3166_screen_blank(io);
      case AZ3166_BUTTONS:
        return io->buttons(request->reading);
      case AZ3166_SCREEN_TEXT:
      case AZ3166_SCREEN_LARGE:
      case AZ3166_SCREEN_MEDIUM:
        if (request->operation == AZ3166_SCREEN_TEXT)
          {
            ret = screen_row(io, request->value, request->text);
          }
        else if (request->operation == AZ3166_SCREEN_LARGE)
          {
            ret = screen_large_row(io, request->value, request->text);
          }
        else
          {
            ret = screen_medium_row(io, request->value, request->text);
          }
        if (ret >= 0)
          {
            ret = write_reg(io, 0x3c, 0, 0xaf);
          }
        if (ret < 0)
          {
            /* A partial row must not be reported as a successful display. */
            write_reg(io, 0x3c, 0, 0xae);
          }
        return ret;
      default:
        switch (request->target)
          {
            case AZ3166_HTS221:
              ret = read_hts221(io, reading);
              break;
            case AZ3166_LPS22HB:
              ret = read_lps22hb(io, reading);
              break;
            case AZ3166_LSM6DSL:
              ret = read_lsm6dsl(io, reading);
              break;
            default:
              ret = read_lis2mdl(io, reading);
              break;
          }
        if (ret >= 0)
          {
            memcpy(request->reading, reading, sizeof(reading));
          }
        return ret;
    }
}
