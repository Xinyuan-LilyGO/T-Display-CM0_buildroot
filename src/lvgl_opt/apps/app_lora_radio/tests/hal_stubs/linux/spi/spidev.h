#ifndef TEST_HAL_SPIDEV_H
#define TEST_HAL_SPIDEV_H
#include <stdint.h>
#define SPI_MODE_0 0
#define SPI_IOC_WR_MODE 20
#define SPI_IOC_WR_BITS_PER_WORD 21
#define SPI_IOC_WR_MAX_SPEED_HZ 22
#define SPI_IOC_MESSAGE(n) (30 + (n))
struct spi_ioc_transfer {
    uint64_t tx_buf, rx_buf; uint32_t len, speed_hz; uint8_t bits_per_word;
};
#endif
