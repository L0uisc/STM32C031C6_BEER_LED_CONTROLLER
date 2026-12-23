/*
 * uart_stdio.c
 *
 *  Created on: Sep 18, 2026
 *      Author: Louis
 */

#include <stdbool.h>

#include "main.h"

#include "stm32c0xx_hal.h"
#include "stm32c0xx_nucleo.h"

#include "tx_api.h"

// Must be a power of 2
#define UART_BUF_SIZE 0x100

// UART_BUF_WRAP assumes UART_BUF_SIZE is a power of 2.
#define UART_BUF_WRAP(buf_idx) ((buf_idx) & (UART_BUF_SIZE - 1))
#define UART_BUF_AVAIL(buf) UART_BUF_WRAP((((buf)->head >= (buf)->tail ? UART_BUF_SIZE - (buf)->head + (buf)->tail : (buf)->tail - (buf)->head) - 1))

typedef struct {
  volatile uint8_t head;
  volatile uint8_t tail;
  volatile uint8_t buffer[UART_BUF_SIZE];
} io_buffer_t;

extern int __io_putchar(int ch) __attribute__((weak));
volatile uint8_t uart_dma_ready = 0; // Set this to 1 after you initialize your DMA & Mutexes

static io_buffer_t tx_buffer = {};
//static io_buffer_t rx_buffer = {};

static TX_MUTEX tx_mutex;

static TX_MUTEX rx_mutex;

DMA_HandleTypeDef hdma_tx;
DMA_HandleTypeDef hdma_rx;

static VOID Send_Next_DMA_Chunk(VOID);

HAL_StatusTypeDef UARTIO_Init(void)
{
  HAL_StatusTypeDef ret = HAL_OK;

  UART_HandleTypeDef *huart = &hcom_uart[COM1];

  __HAL_UART_CLEAR_FEFLAG(huart);
  __HAL_UART_CLEAR_IDLEFLAG(huart);
  __HAL_UART_CLEAR_NEFLAG(huart);
  __HAL_UART_CLEAR_OREFLAG(huart);
  __HAL_UART_CLEAR_PEFLAG(huart);
  __HAL_UART_CLEAR_FLAG(huart, UART_FLAG_TC);

  HAL_NVIC_EnableIRQ(USART2_IRQn);

  __HAL_UART_ENABLE_IT(huart, UART_IT_TC);

  huart->hdmatx = &hdma_tx;
  huart->hdmatx->Parent = huart;
  huart->hdmatx->Instance = DMA1_Channel1;
  huart->hdmatx->Init.Direction = DMA_MEMORY_TO_PERIPH;
  huart->hdmatx->Init.MemInc = DMA_MINC_ENABLE;
  huart->hdmatx->Init.PeriphInc = DMA_PINC_DISABLE;
  huart->hdmatx->Init.Mode = DMA_NORMAL;
  huart->hdmatx->Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
  huart->hdmatx->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
  huart->hdmatx->Init.Priority = DMA_PRIORITY_VERY_HIGH;
  huart->hdmatx->Init.Request = DMA_REQUEST_USART2_TX;

  __HAL_RCC_DMA1_CLK_ENABLE();

  if ((ret = HAL_DMA_Init(huart->hdmatx)) != HAL_OK)
  {
	printf("Error initializing DMA for UART2 TX: %02X\r\n", ret);
    goto err;
  }

  __HAL_DMA_ENABLE(&hdma_tx);

  HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

  __HAL_DMA_ENABLE_IT(&hdma_tx, DMA_IT_TC);

  huart->hdmarx = &hdma_rx;
  huart->hdmarx->Parent = huart;
  huart->hdmarx->Instance = DMA1_Channel2;
  huart->hdmarx->Init.Direction = DMA_PERIPH_TO_MEMORY;
  huart->hdmarx->Init.MemInc = DMA_MINC_ENABLE;
  huart->hdmarx->Init.PeriphInc = DMA_PINC_DISABLE;
  huart->hdmarx->Init.Mode = DMA_CIRCULAR;
  huart->hdmarx->Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
  huart->hdmarx->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
  huart->hdmarx->Init.Priority = DMA_PRIORITY_VERY_HIGH;
  huart->hdmarx->Init.Request = DMA_REQUEST_USART2_RX;

  if ((ret = HAL_DMA_Init(huart->hdmarx)) != HAL_OK)
  {
	printf("Error initializing DMA for UART2 RX: %02X\r\n", ret);
    goto err;
  }

  __HAL_DMA_ENABLE(&hdma_rx);

  HAL_NVIC_EnableIRQ(DMA1_Channel2_3_IRQn);

  UINT tx_status = TX_SUCCESS;

  if (tx_mutex_create(&tx_mutex, "write mutex", TX_NO_INHERIT) != TX_SUCCESS)
  {
    printf("Error creating write mutex: %02X\r\n", tx_status);
    ret = HAL_ERROR;
    goto err;
  }

  if (tx_mutex_create(&rx_mutex, "read mutex", TX_NO_INHERIT) != TX_SUCCESS)
  {
    printf("Error creating read mutex: %02X\r\n", tx_status);
    ret = HAL_ERROR;
    goto err;
  }

  uart_dma_ready = 1;
err:
  return ret;
}

int _write(int file, char *ptr, int len)
{
  UNUSED(file);

  // fallback blocking I/O implementation
  if (!uart_dma_ready)
  {
    int DataIdx;

    for (DataIdx = 0; DataIdx < len; DataIdx++)
    {
      __io_putchar(*ptr++);
    }
    return len;
  }

  // buffered DMA implementation
  if (tx_mutex_get(&tx_mutex, TX_WAIT_FOREVER) != TX_SUCCESS)
  {
    return 0;
  }

  uint8_t expected_tx_head = UART_BUF_WRAP(tx_buffer.head + len);

  bool is_tx_buffer_wrap = expected_tx_head < tx_buffer.head;

  while (len > UART_BUF_AVAIL(&tx_buffer))
  {
    tx_thread_sleep(1);
  }

  memcpy((uint8_t*)(tx_buffer.buffer + tx_buffer.head), ptr, is_tx_buffer_wrap ? UART_BUF_SIZE - tx_buffer.head : len);
  if (is_tx_buffer_wrap)
  {
    memcpy((uint8_t*)tx_buffer.buffer, ptr + len - expected_tx_head, expected_tx_head);
  }
  tx_buffer.head = expected_tx_head;

  if (hcom_uart[COM1].gState == HAL_UART_STATE_READY) {
	Send_Next_DMA_Chunk();
  }

  tx_mutex_put(&tx_mutex);
  return len;
}

static VOID Send_Next_DMA_Chunk(VOID)
{
  if (tx_buffer.head == tx_buffer.tail)
  {
    return;
  }

  uint8_t send_size = tx_buffer.head > tx_buffer.tail ? tx_buffer.head - tx_buffer.tail : UART_BUF_SIZE - tx_buffer.tail;

  HAL_UART_Transmit_DMA(&hcom_uart[COM1], (const uint8_t*)(tx_buffer.buffer + tx_buffer.tail), send_size);
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == hcom_uart[COM1].Instance)
  {
    tx_buffer.tail = UART_BUF_WRAP(tx_buffer.tail + huart->TxXferSize);

    // Fire off the next chunk if the app wrote more bytes during the last transfer
    Send_Next_DMA_Chunk();
  }
}
