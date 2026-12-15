/**
  * Driver minimo ST7789 (modulo 1.3" 240x240, "GMT130-V1.0", 7 pines sin CS) para STM32 HAL.
  * Solo escritura por SPI (no usa MISO). SPI en modo 3 (CPOL=1, CPHA=2do flanco).
  */
#ifndef ST7789_H
#define ST7789_H

#include "main.h"
#include <stdint.h>

#define ST7789_WIDTH    240
#define ST7789_HEIGHT   240

/* ---- Pines de control (cambialos si chocan con otra cosa de tu placa) ---- */
#define ST7789_DC_PORT          GPIOC
#define ST7789_DC_PIN           GPIO_PIN_3      /* DC  : comando(0) / dato(1)   */
#define ST7789_RST_PORT         GPIOC
#define ST7789_RST_PIN          GPIO_PIN_2      /* RES : reset, activo en bajo  */
#define ST7789_GPIO_CLK_ENABLE() __HAL_RCC_GPIOC_CLK_ENABLE()

/* ---- Colores RGB565 ---- */
#define RGB565(r, g, b)  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define ST7789_BLACK    0x0000
#define ST7789_WHITE    0xFFFF
#define ST7789_RED      0xF800
#define ST7789_GREEN    0x07E0
#define ST7789_BLUE     0x001F
#define ST7789_YELLOW   0xFFE0
#define ST7789_CYAN     0x07FF
#define ST7789_GRAY     0x4208

void ST7789_Init(SPI_HandleTypeDef *hspi);
void ST7789_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void ST7789_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void ST7789_FillScreen(uint16_t color);
void ST7789_DrawBitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *pix);
void ST7789_DrawChar(uint16_t x, uint16_t y, char c, uint16_t color, uint16_t bg, uint8_t scale);
void ST7789_DrawString(uint16_t x, uint16_t y, const char *s, uint16_t color, uint16_t bg, uint8_t scale);

#endif
