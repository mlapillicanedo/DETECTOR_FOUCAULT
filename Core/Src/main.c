/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "cmsis_os.h"
#include "usb_device.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <FreeRTOS.h>
#include "task.h"
#include "semphr.h"
#include "queue.h"
#include <math.h>
#include "st7789.h"
#include "funciones.h"
#include <string.h>
#include "usb_device.h"
#include "usbd_cdc_if.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

#define OFFSET_ADC      2048
#define DEBOUNCE_MS     200u
#define USB_CDC_NATIVO  1u

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;
ADC_HandleTypeDef hadc2;
DMA_HandleTypeDef hdma_adc1;
DMA_HandleTypeDef hdma_adc2;

DAC_HandleTypeDef hdac;
DMA_HandleTypeDef hdma_dac1;

SPI_HandleTypeDef hspi2;
SPI_HandleTypeDef hspi3;

TIM_HandleTypeDef htim2;
TIM_HandleTypeDef htim6;

UART_HandleTypeDef huart2;

osThreadId defaultTaskHandle;
/* USER CODE BEGIN PV */

SemaphoreHandle_t Semaphore_ADC;
SemaphoreHandle_t Semaphore_Reanudar;
SemaphoreHandle_t Semaphore_USB;
SemaphoreHandle_t Semaphore_Local;

QueueHandle_t ColaImpedancia_Display;
QueueHandle_t ColaImpedancia_USB;

extern USBD_HandleTypeDef hUsbDeviceFS;

uint32_t Vector_ADC [MUESTRAS];

uint32_t Vector_DAC [PUNTOS];

volatile Estado_Captura estado_captura = ACTIVO;
volatile Modo_Operacion modo_operacion = LOCAL;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_DAC_Init(void);
static void MX_SPI2_Init(void);
static void MX_SPI3_Init(void);
static void MX_TIM6_Init(void);
static void MX_TIM2_Init(void);
static void MX_ADC2_Init(void);
void StartDefaultTask(void const * argument);

/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

static uint8_t Usb_Conectado(void)
{
	return (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) ? 1u : 0u;
}

static void Usb_Enviar(const char *d, uint16_t n)
{
	if (!Usb_Conectado()) return;

	uint32_t t0 = HAL_GetTick();
	while (CDC_Transmit_FS((uint8_t *)d, n) == USBD_BUSY && (HAL_GetTick() - t0) < 20)
	{
		vTaskDelay(1);
	}
}


void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
	static uint32_t t_pausa   = (uint32_t)(0u - DEBOUNCE_MS);
	static uint32_t t_usb     = (uint32_t)(0u - DEBOUNCE_MS);

	BaseType_t xHigherPriorityTaskWoken = pdFALSE;
	uint32_t ahora = HAL_GetTick();

	if (GPIO_Pin == Pulsador_Pausa_Pin)
	{
		if ((uint32_t)(ahora - t_pausa) >= DEBOUNCE_MS)
		{
			t_pausa = ahora;

			if (estado_captura == ACTIVO)
			{
				estado_captura = PAUSA;
			}
			else
			{
				estado_captura = ACTIVO;
				if (Semaphore_Reanudar != NULL)
				{
					xSemaphoreGiveFromISR(Semaphore_Reanudar, &xHigherPriorityTaskWoken); // libero semaforo para pausar y reanudar
				}
			}
		}
	}

	if (GPIO_Pin == Pulsador_USB_Pin)
	{
		if ((uint32_t)(ahora - t_usb) >= DEBOUNCE_MS)
		{
			t_usb = ahora;

			if (modo_operacion == LOCAL)
			{
				modo_operacion = USB;
				if (Semaphore_USB != NULL)
				{
					xSemaphoreGiveFromISR(Semaphore_USB, &xHigherPriorityTaskWoken);     // libero semaforo para cambiar al modo usb
				}
			}
			else
			{
				modo_operacion = LOCAL;
				if (Semaphore_Local != NULL)
				{
					xSemaphoreGiveFromISR(Semaphore_Local, &xHigherPriorityTaskWoken);   // libero semaforo para cambiar al modo local
				}
			}
		}
	}

	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef* hadc)
{
    if (hadc->Instance == ADC1)
    {
    	HAL_TIM_Base_Stop(&htim2);  //acá paro el timer para asegurarme de dejar de tomar muestras al momento de hacer la conversion.
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xSemaphoreGiveFromISR(Semaphore_ADC, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
}

void Generacion_Seno(void)
{
	for(int i = 0; i < PUNTOS; i++)
	{
		Vector_DAC[i] = (uint32_t)(1024.0 + 700.0 * sinf(i * (2.0f * (float)PI / PUNTOS)) + 0.5f);
	}
}

void Task_ADC (void * pvParameter)
{
    static int16_t Corriente [MUESTRAS] = {0};
    static int16_t Tension   [MUESTRAS] = {0};

    uint32_t muestra_completa;
	int16_t  corriente_raw;
	int16_t  tension_raw;

    impedancia Z;

    uint8_t armado = 1;

    __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_OVR);
    __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_OVR);

    HAL_ADC_Start(&hadc2);
    HAL_ADCEx_MultiModeStart_DMA(&hadc1, Vector_ADC, MUESTRAS);
    HAL_TIM_Base_Start(&htim2);

    while(1)
    {

        if (!armado)
        {
            while (estado_captura == PAUSA)
            {
                xSemaphoreTake(Semaphore_Reanudar, portMAX_DELAY);
            }

            HAL_TIM_Base_Start(&htim2);
            armado = 1;
        }

        xSemaphoreTake(Semaphore_ADC, portMAX_DELAY);
        armado = 0;

        if (estado_captura == ACTIVO)
        {
			for (uint16_t indice_lectura = 0; indice_lectura < MUESTRAS; indice_lectura++)
			{
				muestra_completa = Vector_ADC[indice_lectura];
				corriente_raw = (int16_t)(muestra_completa & 0xFFFF);
				tension_raw = (int16_t)((muestra_completa >> 16) & 0xFFFF);

				Corriente [indice_lectura] = OFFSET_ADC - corriente_raw;
				Tension   [indice_lectura] = tension_raw - OFFSET_ADC;
			}

			HAL_TIM_Base_Start(&htim2);
			armado = 1;

			Z = Calculo_Impedancia(Tension, Corriente, MUESTRAS, FS, F0);

			xQueueOverwrite(ColaImpedancia_Display, &Z);
			xQueueOverwrite(ColaImpedancia_USB, &Z);
        }
    }
}

void Task_Display (void * pvParameter)
{
	/* Hist: ventana deslizante con las últimas HIST_N magnitudes |Z|
	 * Col:  buffer temporal de una columna vertical de píxeles para el gráfico */
	static float    Hist [HIST_N] = {0};
	static uint16_t Col  [PLOT_H];

	// Variables para el promediado de N_PROM mediciones y últimos valores válidos
	uint32_t n_hist = 0;
	uint32_t cnt = 0;
	float sumR = 0.0f, sumX = 0.0f;

	float R = 0.0f, X = 0.0f, Mag = 0.0f, Fase_deg = 0.0f, L_mH = 0.0f;
	uint8_t hay_dato = 0;      // indica si ya existe al menos un promedio calculado
	uint8_t skip_plot = 0;     // contador para diezmar el redibujado del gráfico

	// Estado previo dibujado en pantalla para evitar repintados innecesarios
	uint8_t estado_valido = 0;
	Estado_Captura e_dib = ACTIVO;

	char txt [40];

	impedancia Z;

	// Inicialización del display ST7789 por SPI3 y secuencia visual de prueba RGB
	ST7789_Init(&hspi3);

	ST7789_FillScreen(ST7789_RED);   HAL_Delay(300);
	ST7789_FillScreen(ST7789_GREEN); HAL_Delay(300);
	ST7789_FillScreen(ST7789_BLUE);  HAL_Delay(300);
	ST7789_FillScreen(ST7789_BLACK);

	while(1)
	{
		uint8_t punto_nuevo = 0;
		uint8_t forzar = 0;

		/* Bloqueo en modo USB
		 * Si yo cambio de modo a modo PC (USB), se muestra la pantalla fija de USB
		 * y la tarea queda dormida esperando Semaphore_Local. El timeout de 100 ms
		 * permite actualizar el cartel PLAY/PAUSA si se pulsa S2 mientras está en USB. */
		if (modo_operacion == USB)
		{
			Pantalla_USB(estado_captura, !USB_CDC_NATIVO);
			Estado_Captura e_usb = estado_captura;

			while (modo_operacion == USB)
			{
				if (xSemaphoreTake(Semaphore_Local, pdMS_TO_TICKS(100)) == pdFALSE)
				{
					if (estado_captura != e_usb)
					{
						e_usb = estado_captura;
						Pantalla_USB_Estado(e_usb);
					}
				}
			}

			// Al volver a modo LOCAL, se limpia la pantalla y se fuerza el redibujado completo
			ST7789_FillScreen(ST7789_BLACK);
			estado_valido = 0;
			forzar = 1;
			skip_plot = 0;
		}

		/* Recepción y promediado de impedancia
		 * Se usa timeout de 50 ms para que, estando en PAUSA (sin datos nuevos),
		 * la tarea siga chequeando cambios de modo o estado. */
		if (xQueueReceive(ColaImpedancia_Display, &Z, pdMS_TO_TICKS(50)) == pdTRUE)
		{
			sumR += Z.R;
			sumX += Z.X;
			cnt++;

			// Cuando se juntan N_PROM muestras, se promedian R y X y se derivan |Z|, fase y L
			if (cnt >= N_PROM)
			{
				R   = sumR / cnt;
				X   = sumX / cnt;
				Mag = sqrtf(R * R + X * X);
				Fase_deg = atan2f(X, R) * (180.0f / PI);
				L_mH     = X / (float)(2.0 * PI * F0) * 20000.0f;

				sumR = 0.0f; sumX = 0.0f; cnt = 0;

				// Desplaza el historial 1 posición a la izquierda e inserta el dato nuevo a la derecha
				memmove(&Hist[0], &Hist[1], (HIST_N - 1) * sizeof(float));
				Hist[HIST_N - 1] = Mag;
				if (n_hist < HIST_N) n_hist++;

				hay_dato = 1;
				punto_nuevo = 1;
			}
		}

		/* Actualización del cartel de estado (esquina superior derecha)
		 * Solo redibuja cuando cambia PLAY/PAUSA o al regresar desde modo USB. */
		Estado_Captura e = estado_captura;

		if (!estado_valido || e != e_dib)
		{
			Pantalla_Estado(e, LOCAL);
			e_dib = e;
			if (!estado_valido) forzar = 1;
			estado_valido = 1;
		}

		// Actualización de las lecturas numéricas (R, X, Z, L, Fase)
		if (hay_dato && (punto_nuevo || forzar))
		{
			Pantalla_Linea( 0, "R=", R,        1, " Ohm", 2, ST7789_WHITE);
			Pantalla_Linea(18, "X=", X,        1, " Ohm", 2, ST7789_WHITE);
			Pantalla_Linea(36, "Z=", Mag,      1, " Ohm", 2, ST7789_YELLOW);
			Pantalla_Linea(54, "L=", L_mH,     2, " mH",  2, ST7789_CYAN);
			Pantalla_Linea(72, "P=", Fase_deg, 1, " deg", 2, ST7789_GREEN);
		}

		// Si todavía no hay datos o no hace falta refrescar el gráfico, vuelve al inicio
		if (!hay_dato || !(punto_nuevo || forzar)) continue;

		// Autoescala vertical del gráfico de |Z|
		{
			// Busca mínimo y máximo únicamente dentro de la porción cargada del historial
			uint32_t ini = HIST_N - n_hist;
			float vmin = Hist[ini], vmax = Hist[ini];
			for (uint32_t i = ini; i < HIST_N; i++)
			{
				if (Hist[i] < vmin) vmin = Hist[i];
				if (Hist[i] > vmax) vmax = Hist[i];
			}

			// Impone un rango mínimo del 2 % respecto al centro para evitar que el ruido amplifique el eje Y
			float centro = 0.5f * (vmax + vmin);
			float span   = vmax - vmin;
			float span_min = 0.02f * fabsf(centro);
			if (span_min < 1.0e-3f) span_min = 1.0e-3f;
			if (span < span_min)
			{
				vmin = centro - 0.5f * span_min;
				vmax = centro + 0.5f * span_min;
				span = span_min;
			}

			// Muestra los límites actuales max/min sobre el borde superior del gráfico
			{
				uint32_t n = 0;
				const char *t = "max=";
				while (*t) txt[n++] = *t++;
				n += Fmt_Fijo(&txt[n], vmax, 1);
				t = "  min=";
				while (*t) txt[n++] = *t++;
				n += Fmt_Fijo(&txt[n], vmin, 1);
				while (n < 38) txt[n++] = ' ';
				txt[n] = 0;
				ST7789_DrawString(0, 90, txt, ST7789_GRAY, ST7789_BLACK, 1);
			}

			// Diezmado de refresco: redibuja el gráfico completo cada 3 puntos nuevos (o al forzar)
			if (!forzar && ++skip_plot < 3) continue;
			skip_plot = 0;

			// Renderizado columna por columna (evita parpadeo y ahorra RAM)
			for (uint32_t x = 0; x < HIST_N; x++)
			{
				// Pinta fondo negro y líneas horizontales de grilla cada 35 px
				for (int r = 0; r < PLOT_H; r++)
				{
					Col[r] = ((r % 35) == 0 || r == PLOT_H - 1) ? ST7789_GRAY : ST7789_BLACK;
				}

				// Traza el segmento vertical entre el punto anterior (y0) y el actual (y1) para mantener la curva continua
				if (x >= ini)
				{
					int y1 = Plot_Y(Hist[x], vmin, span);
					int y0 = (x > ini) ? Plot_Y(Hist[x - 1], vmin, span) : y1;
					int lo = (y0 < y1) ? y0 : y1;
					int hi = (y0 < y1) ? y1 : y0;

					for (int r = lo; r <= hi; r++) Col[r] = ST7789_YELLOW;
				}

				// Envía la columna completa de 1 x PLOT_H píxeles al ST7789
				ST7789_DrawBitmap(x, PLOT_Y, 1, PLOT_H, Col);
			}
		}
	}
}

void Task_USB (void * pvParameter)
{
	impedancia Z;
	char linea[64];            // buffer ASCII para armar cada fila CSV
	float sumR = 0.0f, sumX = 0.0f;
	uint32_t cnt = 0;
	uint8_t enlace_ant = 0;    // recuerda si el host USB ya estaba enumerado en la iteración previa
	float R;
	float X;
	float Mag;
	float Fase;
	float L;

	while(1)
	{
		/* Reposo en modo LOCAL
		 * La tarea permanece bloqueada sin consumir CPU hasta que el pulsador de USB
		 * cambia modo_operacion a USB y libera Semaphore_USB desde la ISR. */
		while (modo_operacion == LOCAL)
		{
			xSemaphoreTake(Semaphore_USB, portMAX_DELAY);
		}

		// Bucle activo de transmisión en modo USB
		while (modo_operacion == USB)
		{
			// Detecta el flanco de conexión del host USB para enviar el encabezado CSV una sola vez
			if (Usb_Conectado() && !enlace_ant)
			{
				const char *cab = "R_ohm,X_ohm,Z_ohm,Fase_deg,L_mH\r\n";
				Usb_Enviar(cab, strlen(cab));
			}
			enlace_ant = Usb_Conectado();

			/* Lee la última impedancia de su cola dedicada; el timeout de 100 ms permite
			 * salir del bucle al volver a LOCAL aunque el sistema esté en PAUSA. */
			if (xQueueReceive(ColaImpedancia_USB, &Z, pdMS_TO_TICKS(100)) == pdTRUE)
			{
				sumR += Z.R;
				sumX += Z.X;
				cnt++;

				/* Promedia N_PROM mediciones igual que el display, calcula los parámetros derivados
				 * y transmite la fila formateada por USB CDC hacia la PC. */
				if (cnt >= N_PROM)
				{
					R    = sumR / cnt;
					X    = sumX / cnt;
					Mag  = sqrtf(R * R + X * X);
					Fase = atan2f(X, R) * (180.0f / PI);
					L    = X / (float)(2.0 * PI * F0) * 20000.0f; // calculo la inductancia de la bobina calibrandola para una frecuencia de 20kHz

					sumR = 0.0f; sumX = 0.0f; cnt = 0;

					uint32_t n = Fmt_Linea_USB(linea, R, X, Mag, Fase, L);
					Usb_Enviar(linea, n);
				}
			}
		}
	}
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_USART2_UART_Init();
  MX_ADC1_Init();
  MX_DAC_Init();
  MX_SPI2_Init();
  MX_SPI3_Init();
  MX_TIM6_Init();
  MX_TIM2_Init();
  MX_ADC2_Init();
  /* USER CODE BEGIN 2 */

  Generacion_Seno();
  HAL_DAC_Start_DMA(&hdac, DAC_CHANNEL_1, Vector_DAC, PUNTOS, DAC_ALIGN_12B_R);
  HAL_TIM_Base_Start(&htim6);
  /* USER CODE END 2 */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */

  Semaphore_ADC = xSemaphoreCreateBinary();
  xSemaphoreTake( Semaphore_ADC, 0 );

  Semaphore_Reanudar = xSemaphoreCreateBinary();
  xSemaphoreTake( Semaphore_Reanudar, 0 );

  Semaphore_USB = xSemaphoreCreateBinary();
  xSemaphoreTake( Semaphore_USB, 0 );

  Semaphore_Local = xSemaphoreCreateBinary();
  xSemaphoreTake( Semaphore_Local, 0 );

  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */

  ColaImpedancia_Display = xQueueCreate( 1, sizeof (impedancia) );
  ColaImpedancia_USB = xQueueCreate( 1, sizeof (impedancia) );

  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* definition and creation of defaultTask */
  osThreadDef(defaultTask, StartDefaultTask, osPriorityNormal, 0, 128);
  defaultTaskHandle = osThreadCreate(osThread(defaultTask), NULL);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */

  xTaskCreate(Task_ADC, "TAREA ADC", 1024 , NULL , tskIDLE_PRIORITY + 1, NULL);
  xTaskCreate(Task_Display, "TAREA DISPLAY", 512 , NULL , tskIDLE_PRIORITY + 2, NULL);
  xTaskCreate(Task_USB, "TAREA USB", 512 , NULL , tskIDLE_PRIORITY + 2, NULL);

  /* USER CODE END RTOS_THREADS */

  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE3);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 72;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 3;
  RCC_OscInitStruct.PLL.PLLR = 2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};
  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.ScanConvMode = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
  hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T2_TRGO;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DMAContinuousRequests = ENABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SEQ_CONV;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_DUALMODE_REGSIMULT;
  multimode.DMAAccessMode = ADC_DMAACCESSMODE_2;
  multimode.TwoSamplingDelay = ADC_TWOSAMPLINGDELAY_5CYCLES;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel its corresponding rank in the sequencer and its sample time.
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = 1;
  sConfig.SamplingTime = ADC_SAMPLETIME_3CYCLES;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief ADC2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC2_Init(void)
{

  /* USER CODE BEGIN ADC2_Init 0 */

  /* USER CODE END ADC2_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC2_Init 1 */

  /* USER CODE END ADC2_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
  */
  hadc2.Instance = ADC2;
  hadc2.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
  hadc2.Init.Resolution = ADC_RESOLUTION_12B;
  hadc2.Init.ScanConvMode = DISABLE;
  hadc2.Init.ContinuousConvMode = DISABLE;
  hadc2.Init.DiscontinuousConvMode = DISABLE;
  hadc2.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc2.Init.NbrOfConversion = 1;
  hadc2.Init.DMAContinuousRequests = ENABLE;
  hadc2.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  if (HAL_ADC_Init(&hadc2) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel its corresponding rank in the sequencer and its sample time.
  */
  sConfig.Channel = ADC_CHANNEL_1;
  sConfig.Rank = 1;
  sConfig.SamplingTime = ADC_SAMPLETIME_3CYCLES;
  if (HAL_ADC_ConfigChannel(&hadc2, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC2_Init 2 */

  /* USER CODE END ADC2_Init 2 */

}

/**
  * @brief DAC Initialization Function
  * @param None
  * @retval None
  */
static void MX_DAC_Init(void)
{

  /* USER CODE BEGIN DAC_Init 0 */

  /* USER CODE END DAC_Init 0 */

  DAC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN DAC_Init 1 */

  /* USER CODE END DAC_Init 1 */

  /** DAC Initialization
  */
  hdac.Instance = DAC;
  if (HAL_DAC_Init(&hdac) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT1 config
  */
  sConfig.DAC_Trigger = DAC_TRIGGER_T6_TRGO;
  sConfig.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
  if (HAL_DAC_ConfigChannel(&hdac, &sConfig, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DAC_Init 2 */

  /* USER CODE END DAC_Init 2 */

}

/**
  * @brief SPI2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI2_Init(void)
{

  /* USER CODE BEGIN SPI2_Init 0 */

  /* USER CODE END SPI2_Init 0 */

  /* USER CODE BEGIN SPI2_Init 1 */

  /* USER CODE END SPI2_Init 1 */
  /* SPI2 parameter configuration*/
  hspi2.Instance = SPI2;
  hspi2.Init.Mode = SPI_MODE_MASTER;
  hspi2.Init.Direction = SPI_DIRECTION_1LINE;
  hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi2.Init.NSS = SPI_NSS_SOFT;
  hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_2;
  hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi2.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI2_Init 2 */

  /* USER CODE END SPI2_Init 2 */

}

/**
  * @brief SPI3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI3_Init(void)
{

  /* USER CODE BEGIN SPI3_Init 0 */

  /* USER CODE END SPI3_Init 0 */

  /* USER CODE BEGIN SPI3_Init 1 */

  /* USER CODE END SPI3_Init 1 */
  /* SPI3 parameter configuration*/
  hspi3.Instance = SPI3;
  hspi3.Init.Mode = SPI_MODE_MASTER;
  hspi3.Init.Direction = SPI_DIRECTION_2LINES;
  hspi3.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi3.Init.CLKPolarity = SPI_POLARITY_HIGH;
  hspi3.Init.CLKPhase = SPI_PHASE_2EDGE;
  hspi3.Init.NSS = SPI_NSS_SOFT;
  hspi3.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_2;
  hspi3.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi3.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi3.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi3.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI3_Init 2 */

  /* USER CODE END SPI3_Init 2 */

}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 0;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 71;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */

}

/**
  * @brief TIM6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM6_Init(void)
{

  /* USER CODE BEGIN TIM6_Init 0 */

  /* USER CODE END TIM6_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM6_Init 1 */

  /* USER CODE END TIM6_Init 1 */
  htim6.Instance = TIM6;
  htim6.Init.Prescaler = 0;
  htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim6.Init.Period = 11;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM6_Init 2 */

  /* USER CODE END TIM6_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA2_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream5_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
  /* DMA2_Stream0_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA2_Stream0_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA2_Stream0_IRQn);
  /* DMA2_Stream2_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA2_Stream2_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA2_Stream2_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, Display_RES_Pin|Display_DC_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LD2_Pin|GPIO_PIN_15, GPIO_PIN_RESET);

  /*Configure GPIO pin : Pulsador_Pausa_Pin */
  GPIO_InitStruct.Pin = Pulsador_Pausa_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(Pulsador_Pausa_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : Pulsador_USB_Pin */
  GPIO_InitStruct.Pin = Pulsador_USB_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(Pulsador_USB_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : Display_RES_Pin Display_DC_Pin */
  GPIO_InitStruct.Pin = Display_RES_Pin|Display_DC_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : LD2_Pin PA15 */
  GPIO_InitStruct.Pin = LD2_Pin|GPIO_PIN_15;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void const * argument)
{
  /* init code for USB_DEVICE */
  MX_USB_DEVICE_Init();
  /* USER CODE BEGIN 5 */
  /* Infinite loop */
  for(;;)
  {
    osDelay(1);
  }
  /* USER CODE END 5 */
}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM1 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM1)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
