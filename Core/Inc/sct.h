#ifndef SCT_H
#define SCT_H

#include "stm32u5xx_hal.h"

/* Single ADC1 instance; call once after CubeMX peripheral initialization.
 * The caller builds the circular ADC queue before SCT_Init. */
HAL_StatusTypeDef SCT_Init(ADC_HandleTypeDef *hadc, TIM_HandleTypeDef *htim,
                           DMA_HandleTypeDef *hdma, DMA_QListTypeDef *queue);
HAL_StatusTypeDef SCT_Start(void);
void SCT_Process(void);
float SCT_GetCurrentRMS(void);

/* Forward the application HAL callbacks here. */
void SCT_OnHalfComplete(ADC_HandleTypeDef *hadc);
void SCT_OnComplete(ADC_HandleTypeDef *hadc);
void SCT_OnError(ADC_HandleTypeDef *hadc);

/* Original diagnostic symbols, retained for CubeMonitor. */
extern volatile uint32_t dma_half_count;
extern volatile uint32_t dma_full_count;
extern volatile uint32_t dma_event_count;
extern volatile uint32_t adc_error_count;
extern volatile uint32_t adc_error_code;
extern volatile uint32_t buffer_overrun_count;
extern volatile uint32_t processed_blocks;
extern volatile uint32_t last_processed_event;
extern volatile uint16_t adc_min;
extern volatile uint16_t adc_max;
extern volatile float adc_mean;
extern volatile float adc_bias_voltage;
extern volatile float rms_counts;
extern volatile float voltage_rms;
extern volatile float current_rms;
extern volatile uint32_t clipping_count;

#endif /* SCT_H */
