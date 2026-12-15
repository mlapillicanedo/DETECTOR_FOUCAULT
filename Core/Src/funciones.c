#include "funciones.h"
#include "st7789.h"
#include <math.h>

impedancia Calculo_Impedancia(const int16_t *Tension, const int16_t *Corriente, uint32_t N, double fs, double f0)
{
    const float wc = (float)(2.0 * PI * f0 / fs);

    float aux;
    float V_Real = 0.0f;
    float V_Im = 0.0f;
    float I_Real = 0.0f;
    float I_Im = 0.0f;
    float C;
	float S;
	float V_med = 0.0f;
	float I_med = 0.0f;

	float rel_R;
	float rel_X;
	float w0;
	float w0_RC;
	float den_Zf;
	float Zf_Real;
	float Zf_Im;

    impedancia Z;

    for(uint32_t n = 0; n < N; n++)
	{
		V_med += Tension[n];
		I_med += Corriente[n];
	}
    V_med /= N;
    I_med /= N;

    for(uint32_t n = 0; n < N; n++)
	{
		C = cosf(wc * n);
		S = sinf(wc * n);

		float v = Tension[n]   - V_med;
		float i = Corriente[n] - I_med;

		V_Real += v * C;
		V_Im   -= v * S;

		I_Real += i * C;
		I_Im   -= i * S;
	}

	aux = I_Real * I_Real + I_Im * I_Im;

	if (aux < 1e-12f)
	{
		Z.R = 0.0f;
		Z.X = 0.0f;
		Z.Mag = 0.0f;
		Z.Phase = 0.0f;
		return Z;
	}

	rel_R = (V_Real * I_Real + V_Im * I_Im) / aux;
	rel_X = (V_Im * I_Real - V_Real * I_Im) / aux;

	w0      = (float)(2.0 * PI * f0);
	w0_RC   = w0 * R5_TIA * C4_TIA;
	den_Zf  = 1.0f + w0_RC * w0_RC;
	Zf_Real = R5_TIA / den_Zf;
	Zf_Im   = -(R5_TIA * w0_RC) / den_Zf;

	Z.R = rel_R * Zf_Real - rel_X * Zf_Im;
	Z.X = rel_R * Zf_Im   + rel_X * Zf_Real;

	Z.Mag   = sqrtf(Z.R * Z.R + Z.X * Z.X);
	Z.Phase = atan2f(Z.X, Z.R);

	return Z;
}

uint32_t Fmt_Fijo(char *d, float v, uint8_t dec)
{
	char *p = d;
	char tmp[12];
	uint32_t sc = 1, t, ip, fp;
	int n = 0;

	if (v < 0.0f) { *p++ = '-'; v = -v; }
	if (v > 1.0e7f) v = 1.0e7f;

	for (uint8_t i = 0; i < dec; i++) sc *= 10;

	t  = (uint32_t)(v * sc + 0.5f);
	ip = t / sc;
	fp = t % sc;

	do { tmp[n++] = '0' + (ip % 10); ip /= 10; } while (ip);
	while (n) *p++ = tmp[--n];

	if (dec)
	{
		*p++ = '.';
		for (uint8_t i = 0; i < dec; i++)
		{
			sc /= 10;
			*p++ = '0' + ((fp / sc) % 10);
		}
	}
	*p = 0;
	return (uint32_t)(p - d);
}

void Pantalla_Linea(uint16_t y, const char *etiq, float v, uint8_t dec, const char *unidad, uint8_t escala, uint16_t color)
{
	char txt[24];
	uint32_t n = 0;

	while (*etiq)   txt[n++] = *etiq++;
	n += Fmt_Fijo(&txt[n], v, dec);
	while (*unidad) txt[n++] = *unidad++;
	while (n < 13)  txt[n++] = ' ';
	txt[n] = 0;

	ST7789_DrawString(0, y, txt, color, ST7789_BLACK, escala);
}

int Plot_Y(float v, float vmin, float span)
{
	int y = (PLOT_H - 1) - (int)((v - vmin) / span * (PLOT_H - 1) + 0.5f);

	if (y < 0) y = 0;
	if (y > PLOT_H - 1) y = PLOT_H - 1;
	return y;
}

static void Estado_Linea(uint16_t y, const char *t, uint16_t color)
{
	char b[13];
	uint32_t n = 0;

	while (*t && n < 12) b[n++] = *t++;
	while (n < 12)       b[n++] = ' ';
	b[n] = 0;

	ST7789_DrawString(164, y, b, color, ST7789_BLACK, 1);
}

void Pantalla_Estado(Estado_Captura e, Modo_Operacion mo)
{
	Estado_Linea( 2, (mo == USB)   ? "USB"   : "LOCAL", (mo == USB)   ? ST7789_CYAN : ST7789_GREEN);
	Estado_Linea(14, (e  == PAUSA) ? "PAUSA" : "PLAY",  (e  == PAUSA) ? ST7789_RED  : ST7789_GREEN);
	Estado_Linea(26, "MAGNITUD", ST7789_YELLOW);
}


void Pantalla_USB_Estado(Estado_Captura e)
{
	ST7789_DrawString(75, 150, (e == PAUSA) ? "PAUSA" : "PLAY ", (e == PAUSA) ? ST7789_RED : ST7789_GREEN, ST7789_BLACK, 3);
}

void Pantalla_USB(Estado_Captura e, uint8_t con_baudios)
{
	ST7789_FillScreen(ST7789_BLACK);

	ST7789_DrawStringBig(35, 50, "USB", ST7789_CYAN, 10);

	Pantalla_USB_Estado(e);

	if (con_baudios) ST7789_DrawString(42, 195, "PC 115200 8N1", ST7789_GRAY, ST7789_BLACK, 2);
	else             ST7789_DrawString(90, 195, "PC CDC",        ST7789_GRAY, ST7789_BLACK, 2);
}

uint32_t Fmt_Linea_USB(char *d, float R, float X, float Mag, float Fase, float L_mH)
{
	uint32_t n = 0;

	n += Fmt_Fijo(&d[n], R,    2); d[n++] = ',';
	n += Fmt_Fijo(&d[n], X,    2); d[n++] = ',';
	n += Fmt_Fijo(&d[n], Mag,  2); d[n++] = ',';
	n += Fmt_Fijo(&d[n], Fase, 2); d[n++] = ',';
	n += Fmt_Fijo(&d[n], L_mH, 3);
	d[n++] = '\r'; d[n++] = '\n'; d[n] = 0;
	return n;
}
