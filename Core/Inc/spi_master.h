
#ifndef SPI_MASTER_H
#define SPI_MASTER_H

#include "main.h"
#include <stdint.h>

#define SPI_BLOCK_SIZE 1024U

typedef enum
{
    SPI_MASTER_IDLE = 0,
    SPI_MASTER_WAIT_READY_LOW,
    SPI_MASTER_WAIT_READY_HIGH,
    SPI_MASTER_TRANSFER,
    SPI_MASTER_COMPLETE,
    SPI_MASTER_ERROR
} SPI_MasterState;

void SPI_Master_Init(void);

uint8_t SPI_Master_Start(uint8_t *data, uint16_t length);

void SPI_Master_Process(void);

SPI_MasterState SPI_Master_GetState(void);

uint8_t SPI_Master_IsBusy(void);

uint8_t SPI_Master_HasError(void);

void SPI_Master_ClearError(void);

#endif
