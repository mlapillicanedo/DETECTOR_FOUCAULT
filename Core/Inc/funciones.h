/*
 * funciones.h
 */

#ifndef INC_FUNCIONES_H_
#define INC_FUNCIONES_H_

#include "stdint.h"

typedef struct
{
	float R;
	float X;
	float Mag;
	float Phase;
}impedancia;

typedef enum{ACTIVO, PAUSA} Estado_Captura;

typedef enum{LOCAL, USB} Modo_Operacion;

#define PUNTOS      ((uint32_t) 256)
#define MUESTRAS    ((uint32_t) 2048)
#define PI          (3.14159265358979323846)

#define F0          23437.5
#define FS          1000000.0

#define R5_TIA      1000.0f
#define C4_TIA      820e-12f

#define HIST_N      240
#define N_PROM      4
#define PLOT_Y      100
#define PLOT_H      140

impedancia Calculo_Impedancia(const int16_t *Tension, const int16_t *Corriente, uint32_t N, double fs, double f0);

uint32_t Fmt_Fijo(char *d, float v, uint8_t dec);

void Pantalla_Linea(uint16_t y, const char *etiq, float v, uint8_t dec, const char *unidad, uint8_t escala, uint16_t color);

int Plot_Y(float v, float vmin, float span);

void     Pantalla_Estado(Estado_Captura e, Modo_Operacion mo);
void     Pantalla_USB(Estado_Captura e, uint8_t con_baudios);
void     Pantalla_USB_Estado(Estado_Captura e);
uint32_t Fmt_Linea_USB(char *d, float R, float X, float Mag, float Fase, float L_mH);

#endif /* INC_FUNCIONES_H_ */
