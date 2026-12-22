#ifndef __ST7735_H
#define __ST7735_H

#include "main.h"
#include <stdlib.h>

/* สีมาตรฐาน 16-bit RGB565 */
#define ST7735_BLACK   0x0000
#define ST7735_BLUE    0x001F
#define ST7735_RED     0xF800
#define ST7735_GREEN   0x07E0
#define ST7735_CYAN    0x07FF
#define ST7735_MAGENTA 0xF81F
#define ST7735_YELLOW  0xFFE0
#define ST7735_WHITE   0xFFFF

/* Struct เก็บการตั้งค่าและขา Pin ของจอแต่ละตัว */
typedef struct {
    SPI_HandleTypeDef *hspi;

    GPIO_TypeDef *cs_port;
    uint16_t      cs_pin;

    GPIO_TypeDef *dc_port;
    uint16_t      dc_pin;

    GPIO_TypeDef *rst_port;
    uint16_t      rst_pin;

    uint16_t width;
    uint16_t height;
    uint8_t  xstart;
    uint8_t  ystart;
    uint8_t  madctl; // 0xC8 = BGR, 0xC0 = RGB
} ST7735_Handle_t;

/* ฟังก์ชันรับ pointer ของ struct แทนตัวเลข 1, 2 */
void ST7735_Init(ST7735_Handle_t *dev);
void ST7735_FillRect(ST7735_Handle_t *dev, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void ST7735_FillScreen(ST7735_Handle_t *dev, uint16_t color);
void ST7735_FillCircle(ST7735_Handle_t *dev, int16_t x0, int16_t y0, int16_t r, uint16_t color);
void ST7735_FillRoundRect(ST7735_Handle_t *dev, int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);

#endif
