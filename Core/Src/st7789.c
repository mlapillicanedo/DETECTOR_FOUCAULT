#include "st7789.h"

#define SPI_TIMEOUT_MS  100

static SPI_HandleTypeDef *lcd_spi;

/* ------------------------------------------------------------------ */
/* Fuente 5x7 (solo los caracteres que usa la pantalla de impedancia)  */
/* Cada caracter son 5 columnas; el bit 0 es la fila de arriba.        */
/* ------------------------------------------------------------------ */
typedef struct { char c; uint8_t d[5]; } glifo_t;

static const glifo_t fuente[] = {
	{' ', {0x00,0x00,0x00,0x00,0x00}},
	{'-', {0x08,0x08,0x08,0x08,0x08}},
	{'.', {0x00,0x60,0x60,0x00,0x00}},
	{'0', {0x3E,0x51,0x49,0x45,0x3E}},
	{'1', {0x00,0x42,0x7F,0x40,0x00}},
	{'2', {0x42,0x61,0x51,0x49,0x46}},
	{'3', {0x21,0x41,0x45,0x4B,0x31}},
	{'4', {0x18,0x14,0x12,0x7F,0x10}},
	{'5', {0x27,0x45,0x45,0x45,0x39}},
	{'6', {0x3C,0x4A,0x49,0x49,0x30}},
	{'7', {0x01,0x71,0x09,0x05,0x03}},
	{'8', {0x36,0x49,0x49,0x49,0x36}},
	{'9', {0x06,0x49,0x49,0x29,0x1E}},
	{':', {0x00,0x36,0x36,0x00,0x00}},
	{'=', {0x14,0x14,0x14,0x14,0x14}},
	{'A', {0x7E,0x11,0x11,0x11,0x7E}},
	{'B', {0x7F,0x49,0x49,0x49,0x36}},
	{'C', {0x3E,0x41,0x41,0x41,0x22}},
	{'D', {0x7F,0x41,0x41,0x22,0x1C}},
	{'F', {0x7F,0x09,0x09,0x09,0x01}},
	{'G', {0x3E,0x41,0x49,0x49,0x7A}},
	{'I', {0x00,0x41,0x7F,0x41,0x00}},
	{'N', {0x7F,0x04,0x08,0x10,0x7F}},
	{'S', {0x46,0x49,0x49,0x49,0x31}},
	{'T', {0x01,0x01,0x7F,0x01,0x01}},
	{'U', {0x3F,0x40,0x40,0x40,0x3F}},
	{'Y', {0x07,0x08,0x70,0x08,0x07}},
	{'H', {0x7F,0x08,0x08,0x08,0x7F}},
	{'L', {0x7F,0x40,0x40,0x40,0x40}},
	{'M', {0x7F,0x02,0x0C,0x02,0x7F}},
	{'O', {0x3E,0x41,0x41,0x41,0x3E}},
	{'P', {0x7F,0x09,0x09,0x09,0x06}},
	{'R', {0x7F,0x09,0x19,0x29,0x46}},
	{'X', {0x63,0x14,0x08,0x14,0x63}},
	{'Z', {0x61,0x51,0x49,0x45,0x43}},
	{'a', {0x20,0x54,0x54,0x54,0x78}},
	{'d', {0x38,0x44,0x44,0x48,0x7F}},
	{'e', {0x38,0x54,0x54,0x54,0x18}},
	{'g', {0x0C,0x52,0x52,0x52,0x3E}},
	{'h', {0x7F,0x08,0x04,0x04,0x78}},
	{'i', {0x00,0x44,0x7D,0x40,0x00}},
	{'k', {0x7F,0x10,0x28,0x44,0x00}},
	{'m', {0x7C,0x04,0x18,0x04,0x78}},
	{'n', {0x7C,0x08,0x04,0x04,0x78}},
	{'x', {0x44,0x28,0x10,0x28,0x44}},
	{'z', {0x44,0x64,0x54,0x4C,0x44}},
};

static const uint8_t *buscar_glifo(char c)
{
	for (uint32_t i = 0; i < sizeof(fuente) / sizeof(fuente[0]); i++)
	{
		if (fuente[i].c == c) return fuente[i].d;
	}
	return fuente[0].d;   /* caracter desconocido -> espacio */
}

/* ------------------------------------------------------------------ */
/* Acceso bajo nivel                                                   */
/* ------------------------------------------------------------------ */
static void write_cmd(uint8_t cmd)
{
	HAL_GPIO_WritePin(ST7789_DC_PORT, ST7789_DC_PIN, GPIO_PIN_RESET);
	HAL_SPI_Transmit(lcd_spi, &cmd, 1, SPI_TIMEOUT_MS);
}

static void write_data(const uint8_t *data, uint16_t len)
{
	HAL_GPIO_WritePin(ST7789_DC_PORT, ST7789_DC_PIN, GPIO_PIN_SET);
	HAL_SPI_Transmit(lcd_spi, (uint8_t *)data, len, SPI_TIMEOUT_MS);
}

static void write_cmd_data(uint8_t cmd, const uint8_t *data, uint16_t len)
{
	write_cmd(cmd);
	if (len) write_data(data, len);
}

/* ------------------------------------------------------------------ */
/* API                                                                 */
/* ------------------------------------------------------------------ */
void ST7789_Init(SPI_HandleTypeDef *hspi)
{
	GPIO_InitTypeDef g = {0};
	const uint8_t colmod = 0x55;   /* 16 bits por pixel (RGB565) */
	const uint8_t madctl = 0x00;   /* orden RGB. Si rojo y azul salen cambiados: 0x08 */

	lcd_spi = hspi;

	ST7789_GPIO_CLK_ENABLE();
	g.Pin   = ST7789_DC_PIN | ST7789_RST_PIN;
	g.Mode  = GPIO_MODE_OUTPUT_PP;
	g.Pull  = GPIO_NOPULL;
	g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
	HAL_GPIO_Init(ST7789_DC_PORT, &g);   /* DC y RST estan en el mismo puerto */

	/* Reset por hardware */
	HAL_GPIO_WritePin(ST7789_RST_PORT, ST7789_RST_PIN, GPIO_PIN_SET);
	HAL_Delay(10);
	HAL_GPIO_WritePin(ST7789_RST_PORT, ST7789_RST_PIN, GPIO_PIN_RESET);
	HAL_Delay(20);
	HAL_GPIO_WritePin(ST7789_RST_PORT, ST7789_RST_PIN, GPIO_PIN_SET);
	HAL_Delay(150);

	write_cmd(0x01);                       /* SWRESET */
	HAL_Delay(150);
	write_cmd(0x11);                       /* SLPOUT: salir de sleep */
	HAL_Delay(120);
	write_cmd_data(0x3A, &colmod, 1);      /* COLMOD */
	write_cmd_data(0x36, &madctl, 1);      /* MADCTL */
	write_cmd(0x21);                       /* INVON: los paneles IPS ST7789 lo necesitan */
	write_cmd(0x13);                       /* NORON */
	write_cmd(0x29);                       /* DISPON */
	HAL_Delay(20);

	ST7789_FillScreen(ST7789_BLACK);
}

void ST7789_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
	uint8_t d[4];

	d[0] = x0 >> 8; d[1] = x0 & 0xFF; d[2] = x1 >> 8; d[3] = x1 & 0xFF;
	write_cmd_data(0x2A, d, 4);            /* CASET */

	d[0] = y0 >> 8; d[1] = y0 & 0xFF; d[2] = y1 >> 8; d[3] = y1 & 0xFF;
	write_cmd_data(0x2B, d, 4);            /* RASET */

	write_cmd(0x2C);                       /* RAMWR: a partir de aca van pixeles */
}

void ST7789_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
	static uint8_t buf[2 * ST7789_WIDTH];
	uint32_t total, n;

	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > ST7789_WIDTH)  w = ST7789_WIDTH  - x;
	if (y + h > ST7789_HEIGHT) h = ST7789_HEIGHT - y;
	if (w <= 0 || h <= 0) return;

	for (uint32_t i = 0; i < ST7789_WIDTH; i++)
	{
		buf[2 * i]     = color >> 8;
		buf[2 * i + 1] = color & 0xFF;
	}

	ST7789_SetWindow(x, y, x + w - 1, y + h - 1);

	total = (uint32_t)w * (uint32_t)h;
	while (total)
	{
		n = (total > ST7789_WIDTH) ? ST7789_WIDTH : total;
		write_data(buf, 2 * n);
		total -= n;
	}
}

void ST7789_FillScreen(uint16_t color)
{
	ST7789_FillRect(0, 0, ST7789_WIDTH, ST7789_HEIGHT, color);
}

void ST7789_DrawBitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *pix)
{
	uint8_t tmp[2 * 128];
	uint32_t total = (uint32_t)w * h, n, k = 0;

	if (w == 0 || h == 0 || x + w > ST7789_WIDTH || y + h > ST7789_HEIGHT) return;

	ST7789_SetWindow(x, y, x + w - 1, y + h - 1);

	while (total)
	{
		n = (total > 128) ? 128 : total;
		for (uint32_t i = 0; i < n; i++)
		{
			tmp[2 * i]     = pix[k + i] >> 8;     /* el ST7789 espera el byte alto primero */
			tmp[2 * i + 1] = pix[k + i] & 0xFF;
		}
		write_data(tmp, 2 * n);
		k += n;
		total -= n;
	}
}

void ST7789_DrawChar(uint16_t x, uint16_t y, char c, uint16_t color, uint16_t bg, uint8_t scale)
{
	static uint8_t buf[2 * 6 * 8 * 4 * 4];   /* hasta escala 4 */
	const uint8_t *g = buscar_glifo(c);
	uint16_t w, h;
	uint32_t k = 0;

	if (scale < 1) scale = 1;
	if (scale > 4) scale = 4;
	w = 6 * scale;                           /* 5 columnas + 1 de separacion */
	h = 8 * scale;                           /* 7 filas + 1 de separacion */
	if (x + w > ST7789_WIDTH || y + h > ST7789_HEIGHT) return;

	for (uint16_t row = 0; row < h; row++)
	{
		uint16_t fr = row / scale;
		for (uint16_t col = 0; col < w; col++)
		{
			uint16_t fc = col / scale;
			uint16_t px = (fc < 5 && fr < 7 && ((g[fc] >> fr) & 1)) ? color : bg;
			buf[k++] = px >> 8;
			buf[k++] = px & 0xFF;
		}
	}

	ST7789_SetWindow(x, y, x + w - 1, y + h - 1);
	write_data(buf, k);
}

void ST7789_DrawString(uint16_t x, uint16_t y, const char *s, uint16_t color, uint16_t bg, uint8_t scale)
{
	while (*s)
	{
		ST7789_DrawChar(x, y, *s++, color, bg, scale);
		x += 6 * scale;
	}
}

/* Texto grande (cualquier escala): cada pixel de la fuente 5x7 se dibuja como un bloque.
 * Se juntan los pixeles consecutivos de cada columna en un solo rectangulo. Usar sobre fondo ya limpio. */
void ST7789_DrawStringBig(uint16_t x, uint16_t y, const char *s, uint16_t color, uint8_t escala)
{
	while (*s)
	{
		const uint8_t *g = buscar_glifo(*s++);

		for (uint8_t col = 0; col < 5; col++)
		{
			uint8_t fila = 0;
			while (fila < 7)
			{
				if ((g[col] >> fila) & 1)
				{
					uint8_t ini = fila;
					while (fila < 7 && ((g[col] >> fila) & 1)) fila++;
					ST7789_FillRect(x + col * escala, y + ini * escala, escala, (fila - ini) * escala, color);
				}
				else
				{
					fila++;
				}
			}
		}
		x += 6 * escala;
	}
}
