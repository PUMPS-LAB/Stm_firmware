#ifndef SPI_MASTER_H
#define SPI_MASTER_H

#include <stdint.h>
#include <stdbool.h>

#define SPI_BLOCK_SIZE 1024U

/* Driver states */
typedef enum
{
    SPI_MASTER_IDLE = 0,
    SPI_MASTER_WAIT_READY,
    SPI_MASTER_TRANSFER,
    SPI_MASTER_COMPLETE,
    SPI_MASTER_ERROR

} SPI_MasterState;


/* Driver error codes */
typedef enum
{
    SPI_MASTER_ERR_NONE = 0,
    SPI_MASTER_ERR_CONFIG,
    SPI_MASTER_ERR_READY_TIMEOUT,
    SPI_MASTER_ERR_TRANSFER_TIMEOUT,
    SPI_MASTER_ERR_HAL_START,
    SPI_MASTER_ERR_HAL_TRANSFER,
    SPI_MASTER_ERR_INVALID_STATE

} SPI_MasterError;


/* Error diagnostics */
typedef struct
{
    SPI_MasterError error;

    uint32_t hal_error;
    uint32_t start_status;
    uint32_t abort_status;

} SPI_MasterDiagnostics;


/* Public API */

/* Call once after CubeMX peripheral initialization. */
bool SPI_Master_Init(void);

/* Submit one complete 1024-byte block. */
bool SPI_Master_Start(const uint8_t *data, uint16_t length);

/* Call frequently from the main loop. */
void SPI_Master_Process(void);

/* Driver status */
SPI_MasterState SPI_Master_GetState(void);

bool SPI_Master_IsBusy(void);

bool SPI_Master_HasError(void);

SPI_MasterDiagnostics SPI_Master_GetDiagnostics(void);

#endif
