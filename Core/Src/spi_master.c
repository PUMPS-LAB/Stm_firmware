
#include "spi_master.h"
#include <string.h>
#include <stddef.h>
/*
 * CubeMX generated SPI handle.
 * GPDMA TX and RX are linked to hspi1 by CubeMX.
 */
extern SPI_HandleTypeDef hspi1;

/*
 * STM32 GPIO configuration
 */
#define SPI_READY_PORT       GPIOA
#define SPI_READY_PIN        GPIO_PIN_8

#define SPI_CS_PORT          GPIOB
#define SPI_CS_PIN           GPIO_PIN_5
static uint8_t first_transfer = 1;
/*
 * Buffers
 *
 * STM32U5 has a data cache.
 * These buffers must be aligned and cache coherency
 * must be handled if they are placed in cacheable RAM.
 */
static uint8_t spi_tx_buffer[SPI_BLOCK_SIZE]
    __attribute__((aligned(32)));

static uint8_t spi_rx_buffer[SPI_BLOCK_SIZE]
    __attribute__((aligned(32)));

static volatile SPI_MasterState spi_state = SPI_MASTER_IDLE;

static volatile uint8_t spi_error = 0;
static volatile uint8_t spi_complete = 0;

static uint16_t current_length = 0;


/* -------------------------------------------------------
   CS CONTROL
------------------------------------------------------- */

static void SPI_CS_Low(void)
{
    HAL_GPIO_WritePin(
        SPI_CS_PORT,
        SPI_CS_PIN,
        GPIO_PIN_RESET
    );
}

static void SPI_CS_High(void)
{
    HAL_GPIO_WritePin(
        SPI_CS_PORT,
        SPI_CS_PIN,
        GPIO_PIN_SET
    );
}


/* -------------------------------------------------------
   READY INPUT
------------------------------------------------------- */

static uint8_t SPI_IsReady(void)
{
    return (
        HAL_GPIO_ReadPin(
            SPI_READY_PORT,
            SPI_READY_PIN
        ) == GPIO_PIN_SET
    );
}


/* -------------------------------------------------------
   INITIALIZATION
------------------------------------------------------- */

void SPI_Master_Init(void)
{
    SPI_CS_High();

    first_transfer = 1;

    spi_state = SPI_MASTER_IDLE;

    spi_error = 0;

    spi_complete = 0;

    current_length = 0;

    memset(spi_tx_buffer, 0, sizeof(spi_tx_buffer));

    memset(spi_rx_buffer, 0, sizeof(spi_rx_buffer));
}


/* -------------------------------------------------------
   START TRANSFER
------------------------------------------------------- */

uint8_t SPI_Master_Start(uint8_t *data, uint16_t length)
{
    if (data == NULL)
        return 0;

    if (length == 0 || length > SPI_BLOCK_SIZE)
        return 0;

    if (spi_state != SPI_MASTER_IDLE &&
        spi_state != SPI_MASTER_COMPLETE)
        return 0;

    memcpy(spi_tx_buffer, data, length);
    memset(spi_rx_buffer, 0, length);

    current_length = length;

    spi_complete = 0;
    spi_error = 0;

    if (first_transfer)
    {
        spi_state = SPI_MASTER_WAIT_READY_HIGH;
        first_transfer = 0;
    }
    else
    {
        spi_state = SPI_MASTER_WAIT_READY_LOW;
    }

    return 1;
}


/* -------------------------------------------------------
   MAIN PROCESSING FUNCTION
   Call frequently from main loop.
------------------------------------------------------- */

void SPI_Master_Process(void)
{
    HAL_StatusTypeDef status;

    switch (spi_state)
    {
        case SPI_MASTER_IDLE:
        case SPI_MASTER_COMPLETE:
        case SPI_MASTER_ERROR:
            break;

        /* Wait until ESP32 releases the previous transaction */
        case SPI_MASTER_WAIT_READY_LOW:

            if (!SPI_IsReady())
            {
                spi_state = SPI_MASTER_WAIT_READY_HIGH;
            }

            break;

        /* Wait until ESP32 queues the next transaction */
        case SPI_MASTER_WAIT_READY_HIGH:

            if (SPI_IsReady())
            {
                SPI_CS_Low();

                status = HAL_SPI_TransmitReceive_DMA(
                    &hspi1,
                    spi_tx_buffer,
                    spi_rx_buffer,
                    current_length
                );

                if (status == HAL_OK)
                {
                    spi_state = SPI_MASTER_TRANSFER;
                }
                else
                {
                    SPI_CS_High();
                    spi_error = 1;
                    spi_state = SPI_MASTER_ERROR;
                }
            }

            break;

        case SPI_MASTER_TRANSFER:

            if (spi_error)
            {
                SPI_CS_High();
                spi_state = SPI_MASTER_ERROR;
            }
            else if (spi_complete)
            {
                spi_complete = 0;
                spi_state = SPI_MASTER_COMPLETE;
            }

            break;

        default:

            SPI_CS_High();
            spi_error = 1;
            spi_state = SPI_MASTER_ERROR;

            break;
    }
}


/* -------------------------------------------------------
   DMA CALLBACK
------------------------------------------------------- */

void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance == SPI1)
    {
        SPI_CS_High();

        spi_complete = 1;
    }
}


/* -------------------------------------------------------
   ERROR CALLBACK
------------------------------------------------------- */

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance == SPI1)
    {
        SPI_CS_High();

        spi_error = 1;
    }
}


/* -------------------------------------------------------
   STATE ACCESSORS
------------------------------------------------------- */

SPI_MasterState SPI_Master_GetState(void)
{
    return spi_state;
}


uint8_t SPI_Master_IsBusy(void)
{
    return (
        spi_state == SPI_MASTER_WAIT_READY_LOW ||
        spi_state == SPI_MASTER_WAIT_READY_HIGH ||
        spi_state == SPI_MASTER_TRANSFER
    );
}


uint8_t SPI_Master_HasError(void)
{
    return spi_error;
}


void SPI_Master_ClearError(void)
{
    if (spi_state == SPI_MASTER_ERROR)
    {
        spi_error = 0;

        spi_complete = 0;

        spi_state = SPI_MASTER_IDLE;

        SPI_CS_High();

        HAL_SPI_Abort(&hspi1);
    }
}
