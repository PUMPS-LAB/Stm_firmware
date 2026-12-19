#include "sct.h"
#include <math.h>

#define ADC_BUFFER_SIZE  1600U
#define ADC_HALF_SIZE    800U
#define ADC_MAX_VALUE    4095.0f
#define ADC_VREF         3.3f
#define SCT_GAIN         50.0f

/* DMA acquisition buffer */
__ALIGNED(4) uint16_t adc_buffer[ADC_BUFFER_SIZE];
/* DMA notification counters */
volatile uint32_t dma_half_count = 0;
volatile uint32_t dma_full_count = 0;
volatile uint32_t dma_event_count = 0;
/* Diagnostics */
volatile uint32_t adc_error_count = 0;
volatile uint32_t adc_error_code = 0;
volatile uint32_t buffer_overrun_count = 0;
volatile uint32_t processed_blocks = 0;
volatile uint32_t last_processed_event = 0;
/* Measurement results */
volatile uint16_t adc_min = 0;
volatile uint16_t adc_max = 0;
volatile float adc_mean = 0.0f;
volatile float adc_bias_voltage = 0.0f;
volatile float rms_counts = 0.0f;
volatile float voltage_rms = 0.0f;
volatile float current_rms = 0.0f;
volatile uint32_t clipping_count = 0;

static ADC_HandleTypeDef *sct_adc;
static TIM_HandleTypeDef *sct_timer;

static void SCT_ProcessBlock(
    const volatile uint16_t *buffer,
    uint32_t size,
    uint32_t event)
{
    uint64_t sum = 0;
    uint64_t sum_sq = 0;
    uint16_t min = 4095;
    uint16_t max = 0;
    uint32_t clipped = 0;
    for (uint32_t i = 0; i < size; i++)
    {
        uint16_t sample = buffer[i];
        sum += sample;
        sum_sq += (uint32_t)sample * sample;
        if (sample < min)
            min = sample;
        if (sample > max)
            max = sample;
        if (sample <= 5 || sample >= 4090)
            clipped++;
    }
    /* Remove DC bias mathematically */
    uint64_t numerator =
        (uint64_t)size * sum_sq - sum * sum;
    float variance =
        (float)numerator /
        ((float)size * (float)size);
    float mean = (float)sum / (float)size;
    float rms = sqrtf(variance);
    float vrms = rms * ADC_VREF / ADC_MAX_VALUE;
    /*
     * Reject the result if DMA advanced to
     * another half during processing.
     */
    if (dma_event_count != event)
    {
        return;
    }
    /* Publish results */
    adc_mean = mean;
    adc_bias_voltage =
        mean * ADC_VREF / ADC_MAX_VALUE;
    adc_min = min;
    adc_max = max;
    rms_counts = rms;
    voltage_rms = vrms;
    current_rms = vrms * SCT_GAIN;
    clipping_count += clipped;
    processed_blocks++;
}

HAL_StatusTypeDef SCT_Init(ADC_HandleTypeDef *hadc, TIM_HandleTypeDef *htim,
                           DMA_HandleTypeDef *hdma, DMA_QListTypeDef *queue)
{
    sct_adc = hadc;
    sct_timer = htim;
    /* Associate queue with DMA channel. */
    if (HAL_DMAEx_List_LinkQ(hdma, queue) != HAL_OK)
    {
        return HAL_ERROR;
    }

    /* Associate DMA channel with ADC. */
    __HAL_LINKDMA(hadc, DMA_Handle, (*hdma));

    if (HAL_ADCEx_Calibration_Start(hadc, ADC_CALIB_OFFSET,
                                   ADC_SINGLE_ENDED) != HAL_OK)
    {
        return HAL_ERROR;
    }
    return HAL_OK;
}

HAL_StatusTypeDef SCT_Start(void)
{
    HAL_Delay(200);

    if (HAL_ADC_Start_DMA(sct_adc, (uint32_t *)adc_buffer,
                          ADC_BUFFER_SIZE) != HAL_OK)
    {
        return HAL_ERROR;
    }

    if (HAL_TIM_Base_Start(sct_timer) != HAL_OK)
    {
        return HAL_ERROR;
    }
    return HAL_OK;
}

void SCT_Process(void)
{
    uint32_t event = dma_event_count;

    if (event != last_processed_event)
    {
        uint32_t pending = event - last_processed_event;

        if (pending > 1U)
        {
            buffer_overrun_count += pending - 1U;
        }

        if (event & 1U)
        {
            SCT_ProcessBlock(&adc_buffer[0], ADC_HALF_SIZE, event);
        }
        else
        {
            SCT_ProcessBlock(&adc_buffer[ADC_HALF_SIZE], ADC_HALF_SIZE, event);
        }

        if (dma_event_count == event)
        {
            last_processed_event = event;
        }
    }
}

float SCT_GetCurrentRMS(void)
{
    return current_rms;
}

void SCT_OnHalfComplete(
    ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC1)
    {
        dma_half_count++;
        dma_event_count++;
    }
}
void SCT_OnComplete(
    ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC1)
    {
        dma_full_count++;
        dma_event_count++;
    }
}
void SCT_OnError(
    ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC1)
    {
        adc_error_count++;
        adc_error_code =
            HAL_ADC_GetError(hadc);
    }
}
