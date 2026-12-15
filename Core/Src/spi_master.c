#include "spi_master.h"
#include "main.h"

#include <string.h>
#include <stddef.h>


/* ======================================================
   CONFIGURATION
====================================================== */

#define SPI_READY_TIMEOUT_MS       1000U
#define SPI_TRANSFER_TIMEOUT_MS      50U

extern SPI_HandleTypeDef hspi1;


/* ======================================================
   DMA BUFFER
====================================================== */

/*
 * Internal SRAM buffer.
 *
 * Owned by the driver while a transaction is pending
 * or active.
 *
 * No data-cache maintenance is required for this
 * internal SRAM buffer in the current U5A5 setup.
 */

static uint8_t spi_tx_buffer[SPI_BLOCK_SIZE]
    __attribute__((aligned(32)));




/* ======================================================
   MAIN CONTEXT VARIABLES
====================================================== */

static SPI_MasterState spi_state = SPI_MASTER_ERROR;

static uint32_t state_enter_tick = 0U;

static bool init_called = false;

static SPI_MasterDiagnostics diagnostics;


/* ======================================================
   INTERRUPT-SHARED VARIABLES
====================================================== */

/*
 * READY credit:
 *
 * 1 = A new READY authorization may be consumed.
 * 0 = Previous authorization has already been consumed.
 *
 * Restored by the READY falling-edge interrupt.
 */

static volatile uint8_t ready_credit = 0U;

/* SPI completion and error events */

static volatile uint8_t irq_complete = 0U;
static volatile uint8_t irq_failed = 0U;

static volatile uint32_t irq_hal_error = 0U;


/* ======================================================
   GPIO HELPERS
====================================================== */

static inline void SPI_CS_Low(void)
{
    HAL_GPIO_WritePin(
        SPI_CS_GPIO_Port,
        SPI_CS_Pin,
        GPIO_PIN_RESET
    );
}


static inline void SPI_CS_High(void)
{
    HAL_GPIO_WritePin(
        SPI_CS_GPIO_Port,
        SPI_CS_Pin,
        GPIO_PIN_SET
    );
}


static inline bool SPI_IsReady(void)
{
    return HAL_GPIO_ReadPin(
        SPI_READY_GPIO_Port,
        SPI_READY_Pin
    ) == GPIO_PIN_SET;
}


/* ======================================================
   STATE MANAGEMENT
====================================================== */

static void SPI_SetState(SPI_MasterState new_state)
{
    spi_state = new_state;

    state_enter_tick = HAL_GetTick();
}


static bool SPI_HasTimedOut(uint32_t timeout_ms)
{
    return (uint32_t)(HAL_GetTick() - state_enter_tick)
           >= timeout_ms;
}


/* ======================================================
   READY AUTHORIZATION
====================================================== */

/*
 * Atomically consume one READY authorization.
 *
 * An interrupt from the previous transaction must not
 * restore a stale authorization after this operation.
 */

static bool SPI_TryClaimReady(void)
{
    bool claimed = false;

    uint32_t primask = __get_PRIMASK();

    __disable_irq();

    if (ready_credit != 0U)
    {
        /*
         * Discard a pending falling-edge event belonging
         * to the previous authorization.
         */
        __HAL_GPIO_EXTI_CLEAR_FALLING_IT(SPI_READY_Pin);

        if (SPI_IsReady())
        {
            ready_credit = 0U;

            SPI_CS_Low();

            claimed = true;
        }
    }

    __set_PRIMASK(primask);

    return claimed;
}


/* ======================================================
   ERROR HANDLING
====================================================== */

/*
 * Communication errors are latched.
 *
 * No new transfer is accepted after an error.
 * Recovery requires controlled reinitialization/reset
 * of both communication endpoints.
 */

static void SPI_Fail(
    SPI_MasterError error,
    bool abort_transfer
)
{
    diagnostics.error = error;

    if (abort_transfer)
    {
        if (irq_failed != 0U)
        {
            diagnostics.hal_error = irq_hal_error;
        }
        else
        {
            diagnostics.hal_error =
                HAL_SPI_GetError(&hspi1);
        }
    }

    SPI_SetState(SPI_MASTER_ERROR);

    /*
     * Terminate selection of the ESP32.
     * Any incomplete block must be rejected by the slave.
     */
    SPI_CS_High();

    if (abort_transfer)
    {
        diagnostics.abort_status =
            (uint32_t)HAL_SPI_Abort(&hspi1);
    }

    /*
     * Even if abort fails, the driver remains in ERROR
     * and the DMA buffer is never reused.
     */
}


/* ======================================================
   INITIALIZATION
====================================================== */

bool SPI_Master_Init(void)
{
    /*
     * This function is startup-only.
     * Do not use it to recover an active driver.
     */
    if (init_called)
    {
        return false;
    }

    init_called = true;

    SPI_CS_High();

    memset(&diagnostics, 0, sizeof(diagnostics));

    /*
     * Verify that the generated peripheral configuration
     * matches the driver's requirements.
     */

    if ((hspi1.Instance != SPI1) ||
        (hspi1.Init.Mode != SPI_MODE_MASTER) ||
        (hspi1.Init.Direction != SPI_DIRECTION_2LINES_TXONLY) ||
        (hspi1.Init.DataSize != SPI_DATASIZE_8BIT) ||
        (hspi1.Init.CLKPolarity != SPI_POLARITY_LOW) ||
        (hspi1.Init.CLKPhase != SPI_PHASE_2EDGE) ||
        (hspi1.Init.FirstBit != SPI_FIRSTBIT_MSB) ||
        (hspi1.Init.NSS != SPI_NSS_SOFT) ||
        (hspi1.hdmatx == NULL) ||
        (HAL_SPI_GetState(&hspi1) != HAL_SPI_STATE_READY))
    {
        SPI_Fail(SPI_MASTER_ERR_CONFIG, false);

        return false;
    }

    /*
     * Initialize the interrupt-shared variables.
     */

    uint32_t primask = __get_PRIMASK();

    __disable_irq();

    __HAL_GPIO_EXTI_CLEAR_FALLING_IT(SPI_READY_Pin);

    ready_credit = 1U;

    irq_complete = 0U;
    irq_failed = 0U;
    irq_hal_error = 0U;

    __set_PRIMASK(primask);

    SPI_SetState(SPI_MASTER_IDLE);

    return true;
}


/* ======================================================
   SUBMIT A NEW BLOCK
====================================================== */

bool SPI_Master_Start(
    const uint8_t *data,
    uint16_t length
)
{
    if (!init_called)
    {
        return false;
    }

    if (data == NULL)
    {
        return false;
    }

    /*
     * Both microcontrollers use fixed-size transactions.
     */

    if (length != SPI_BLOCK_SIZE)
    {
        return false;
    }

    /*
     * Never overwrite a pending or active DMA buffer.
     */

    if ((spi_state != SPI_MASTER_IDLE) &&
        (spi_state != SPI_MASTER_COMPLETE))
    {
        return false;
    }

    /*
     * Copying transfers ownership to the driver.
     * The application can reuse its original buffer
     * after this function returns.
     */

    memcpy(
        spi_tx_buffer,
        data,
        SPI_BLOCK_SIZE
    );

    irq_complete = 0U;
    irq_failed = 0U;
    irq_hal_error = 0U;

    memset(&diagnostics, 0, sizeof(diagnostics));

    SPI_SetState(SPI_MASTER_WAIT_READY);

    return true;
}


/* ======================================================
   NON-BLOCKING STATE MACHINE
====================================================== */

void SPI_Master_Process(void)
{
    HAL_StatusTypeDef status;

    switch (spi_state)
    {
        /* ----------------------------------------------
           Inactive states
        ---------------------------------------------- */

        case SPI_MASTER_IDLE:

        case SPI_MASTER_COMPLETE:

        case SPI_MASTER_ERROR:

            break;


        /* ----------------------------------------------
           Wait for ESP32 authorization
        ---------------------------------------------- */

        case SPI_MASTER_WAIT_READY:

            if (SPI_HasTimedOut(SPI_READY_TIMEOUT_MS))
            {
                SPI_Fail(
                    SPI_MASTER_ERR_READY_TIMEOUT,
                    false
                );

                break;
            }

            if (SPI_TryClaimReady())
            {
                /*
                 * Set the active state before starting DMA.
                 */
                SPI_SetState(SPI_MASTER_TRANSFER);

                status = HAL_SPI_Transmit_DMA(
                    &hspi1,
                    spi_tx_buffer,
                    SPI_BLOCK_SIZE
                );

                diagnostics.start_status =
                    (uint32_t)status;

                if (status != HAL_OK)
                {
                    SPI_Fail(
                        SPI_MASTER_ERR_HAL_START,
                        true
                    );
                }
            }

            break;


        /* ----------------------------------------------
           Wait for SPI completion
        ---------------------------------------------- */

        case SPI_MASTER_TRANSFER:
        {
            uint8_t failed;
            uint8_t complete;

            /*
             * Obtain a consistent snapshot of the
             * interrupt event flags.
             */

            uint32_t primask = __get_PRIMASK();

            __disable_irq();

            failed = irq_failed;
            complete = irq_complete;

            __set_PRIMASK(primask);

            /*
             * Errors take priority over completion.
             */

            if (failed != 0U)
            {
                SPI_Fail(
                    SPI_MASTER_ERR_HAL_TRANSFER,
                    true
                );

                break;
            }

            if (complete != 0U)
            {
                SPI_SetState(SPI_MASTER_COMPLETE);

                break;
            }

            if (SPI_HasTimedOut(SPI_TRANSFER_TIMEOUT_MS))
            {
                SPI_Fail(
                    SPI_MASTER_ERR_TRANSFER_TIMEOUT,
                    true
                );
            }

            break;
        }


        /* ----------------------------------------------
           Unexpected state
        ---------------------------------------------- */

        default:

            SPI_Fail(
                SPI_MASTER_ERR_INVALID_STATE,
                true
            );

            break;
    }
}


/* ======================================================
   SPI COMPLETION CALLBACK
====================================================== */

/*
 * Called by the STM32U5 HAL after the SPI transmission
 * has completed.
 *
 * The normal-mode DMA completion path enables the
 * SPI End Of Transfer interrupt before calling this
 * application callback.
 */

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi == &hspi1)
    {
        SPI_CS_High();

        irq_complete = 1U;
    }
}


/* ======================================================
   SPI ERROR CALLBACK
====================================================== */

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
    if (hspi == &hspi1)
    {
        irq_hal_error = HAL_SPI_GetError(hspi);

        irq_failed = 1U;
    }
}


/* ======================================================
   READY FALLING-EDGE CALLBACK
====================================================== */

/*
 * Called when the ESP32 deasserts READY.
 *
 * The event remains recorded even if the application
 * does not immediately submit another block.
 */

void HAL_GPIO_EXTI_Falling_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == SPI_READY_Pin)
    {
        ready_credit = 1U;
    }
}


/* ======================================================
   PUBLIC STATUS FUNCTIONS
====================================================== */

SPI_MasterState SPI_Master_GetState(void)
{
    return spi_state;
}


bool SPI_Master_IsBusy(void)
{
    return
        (spi_state == SPI_MASTER_WAIT_READY) ||
        (spi_state == SPI_MASTER_TRANSFER);
}


bool SPI_Master_HasError(void)
{
    return spi_state == SPI_MASTER_ERROR;
}


SPI_MasterDiagnostics SPI_Master_GetDiagnostics(void)
{
    return diagnostics;
}
