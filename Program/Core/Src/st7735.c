#include "st7735.h"

#define ST7735_SWRESET 0x01
#define ST7735_SLPOUT  0x11
#define ST7735_INVOFF  0x20
#define ST7735_DISPON  0x29
#define ST7735_CASET   0x2A
#define ST7735_RASET   0x2B
#define ST7735_RAMWR   0x2C
#define ST7735_MADCTL  0x36
#define ST7735_COLMOD  0x3A

static void ST7735_Select(ST7735_Handle_t *dev) {
    HAL_GPIO_WritePin(dev->cs_port, dev->cs_pin, GPIO_PIN_RESET);
}

static void ST7735_Unselect(ST7735_Handle_t *dev) {
    HAL_GPIO_WritePin(dev->cs_port, dev->cs_pin, GPIO_PIN_SET);
}

static void ST7735_SetDC(ST7735_Handle_t *dev, GPIO_PinState state) {
    HAL_GPIO_WritePin(dev->dc_port, dev->dc_pin, state);
}

static void ST7735_Reset(ST7735_Handle_t *dev) {
    HAL_GPIO_WritePin(dev->rst_port, dev->rst_pin, GPIO_PIN_RESET);
    HAL_Delay(20);
    HAL_GPIO_WritePin(dev->rst_port, dev->rst_pin, GPIO_PIN_SET);
    HAL_Delay(120);
}

static void ST7735_WriteCommand(ST7735_Handle_t *dev, uint8_t cmd) {
    ST7735_SetDC(dev, GPIO_PIN_RESET);
    HAL_SPI_Transmit(dev->hspi, &cmd, 1, HAL_MAX_DELAY);
}

static void ST7735_WriteData(ST7735_Handle_t *dev, uint8_t *buff, size_t buff_size) {
    ST7735_SetDC(dev, GPIO_PIN_SET);
    while (buff_size > 0) {
        uint16_t chunk = (buff_size > 32768) ? 32768 : buff_size;
        HAL_SPI_Transmit(dev->hspi, buff, chunk, HAL_MAX_DELAY);
        buff += chunk;
        buff_size -= chunk;
    }
}

static void ST7735_SetAddressWindow(ST7735_Handle_t *dev, uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1) {
    ST7735_WriteCommand(dev, ST7735_CASET);
    uint8_t data[] = { 0x00, x0 + dev->xstart, 0x00, x1 + dev->xstart };
    ST7735_WriteData(dev, data, sizeof(data));

    ST7735_WriteCommand(dev, ST7735_RASET);
    data[1] = y0 + dev->ystart;
    data[3] = y1 + dev->ystart;
    ST7735_WriteData(dev, data, sizeof(data));

    ST7735_WriteCommand(dev, ST7735_RAMWR);
}

void ST7735_Init(ST7735_Handle_t *dev) {
    ST7735_Select(dev);
    ST7735_Reset(dev);

    ST7735_WriteCommand(dev, ST7735_SWRESET);
    HAL_Delay(150);
    ST7735_WriteCommand(dev, ST7735_SLPOUT);
    HAL_Delay(150);

    ST7735_WriteCommand(dev, ST7735_COLMOD);
    uint8_t colmod = 0x05;
    ST7735_WriteData(dev, &colmod, 1);

    ST7735_WriteCommand(dev, ST7735_MADCTL);
    ST7735_WriteData(dev, &dev->madctl, 1);

    ST7735_WriteCommand(dev, ST7735_INVOFF);
    ST7735_WriteCommand(dev, ST7735_DISPON);
    HAL_Delay(100);
    ST7735_Unselect(dev);
}

void ST7735_FillRect(ST7735_Handle_t *dev, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    if ((x >= dev->width) || (y >= dev->height) || (w == 0) || (h == 0)) return;
    if ((x + w - 1) >= dev->width)  w = dev->width  - x;
    if ((y + h - 1) >= dev->height) h = dev->height - y;

    ST7735_Select(dev);
    ST7735_SetAddressWindow(dev, x, y, x + w - 1, y + h - 1);

    uint8_t line_buf[512];
    uint8_t hi = color >> 8, lo = color & 0xFF;
    for (int i = 0; i < 256; i++) {
        line_buf[i * 2] = hi;
        line_buf[i * 2 + 1] = lo;
    }

    ST7735_SetDC(dev, GPIO_PIN_SET);
    uint32_t total_pixels = (uint32_t)w * h;
    while (total_pixels > 0) {
        uint16_t chunk = (total_pixels > 256) ? 256 : total_pixels;
        HAL_SPI_Transmit(dev->hspi, line_buf, chunk * 2, HAL_MAX_DELAY);
        total_pixels -= chunk;
    }
    ST7735_Unselect(dev);
}

void ST7735_FillScreen(ST7735_Handle_t *dev, uint16_t color) {
    ST7735_FillRect(dev, 0, 0, dev->width, dev->height, color);
}

void ST7735_FillCircle(ST7735_Handle_t *dev, int16_t x0, int16_t y0, int16_t r, uint16_t color) {
    ST7735_FillRect(dev, x0, y0 - r, 1, 2 * r + 1, color);
    int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
    while (x < y) {
        if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
        x++; ddF_x += 2; f += ddF_x;
        ST7735_FillRect(dev, x0 + x, y0 - y, 1, 2 * y + 1, color);
        ST7735_FillRect(dev, x0 - x, y0 - y, 1, 2 * y + 1, color);
        ST7735_FillRect(dev, x0 + y, y0 - x, 1, 2 * x + 1, color);
        ST7735_FillRect(dev, x0 - y, y0 - x, 1, 2 * x + 1, color);
    }
}

void ST7735_FillRoundRect(ST7735_Handle_t *dev, int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color) {
    ST7735_FillRect(dev, x + r, y, w - 2 * r, h, color);
    int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, cx = 0, cy = r;
    while (cx < cy) {
        if (f >= 0) { cy--; ddF_y += 2; f += ddF_y; }
        cx++; ddF_x += 2; f += ddF_x;
        ST7735_FillRect(dev, x + w - r - 1 + cx, y + r - cy, 1, h - 2 * r + 2 * cy, color);
        ST7735_FillRect(dev, x + w - r - 1 + cy, y + r - cx, 1, h - 2 * r + 2 * cx, color);
        ST7735_FillRect(dev, x + r - cx,         y + r - cy, 1, h - 2 * r + 2 * cy, color);
        ST7735_FillRect(dev, x + r - cy,         y + r - cx, 1, h - 2 * r + 2 * cx, color);
    }
}
