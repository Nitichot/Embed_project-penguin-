/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  */
/* USER CODE END Header */
#include "main.h"
#include "adc.h"
#include "dac.h"
#include "dma.h"
#include "app_fatfs.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* USER CODE BEGIN Includes */
#include "st7735.h"
#include <string.h>
#include <stdlib.h>
/* USER CODE END Includes */

/* USER CODE BEGIN PTD */
typedef struct {
    TIM_HandleTypeDef *htim;
    uint32_t           channel;
    uint16_t           min_pulse_us; // 500 us = 0 องศา
    uint16_t           max_pulse_us; // 2500 us = 180 องศา
    float              max_angle;
} Servo_Handle_t;

typedef enum {
    EYE_NORMAL    = 0,
    EYE_HAPPY     = 1,
    EYE_SLEEPY    = 2,
    EYE_SURPRISED = 3,
    EYE_HEART     = 4,
    EYE_COUNT
} EyeStyle_t;
/* USER CODE END PTD */

/* USER CODE BEGIN PV */
/* SD Card */
FATFS fs;
FIL fil;
FRESULT fres_mount = 99;
FRESULT fres_open  = 99;
UINT bytes_read    = 0;
char sd_buffer[64];

/* หน้าจอคู่ ST7735 */
volatile uint8_t lcd_status = 0;

ST7735_Handle_t eye_left = {
    .hspi     = &hspi3,
    .cs_port  = SPI3_CS1_GPIO_Port,
    .cs_pin   = SPI3_CS1_Pin,
    .dc_port  = SPI3_A01_GPIO_Port,
    .dc_pin   = SPI3_A01_Pin,
    .rst_port = SPI3_RESET1_GPIO_Port,
    .rst_pin  = SPI3_RESET1_Pin,
    .width    = 128,
    .height   = 128,
    .xstart   = 2,
    .ystart   = 3,
    .madctl   = 0xC8 // BGR
};

ST7735_Handle_t eye_right = {
    .hspi     = &hspi3,
    .cs_port  = SPI3_CS2_GPIO_Port,
    .cs_pin   = SPI3_CS2_Pin,
    .dc_port  = SPI3_A02_GPIO_Port,
    .dc_pin   = SPI3_A02_Pin,
    .rst_port = SPI3_RESET2_GPIO_Port,
    .rst_pin  = SPI3_RESET2_Pin,
    .width    = 128,
    .height   = 128,
    .xstart   = 2,
    .ystart   = 3,
    .madctl   = 0xC8 // BGR
};

/* --- ไมโครโฟน (ADC1 PA0) -> ลำโพง (DAC2 PA6) @ ~16 kHz --- */
volatile uint16_t mic_raw     = 2048;    // ค่าดิบจาก ADC1 (0 - 4095)
volatile uint16_t mic_peak    = 0;       // ความดังเฉลี่ยสูงสุด
volatile float    mic_bias_f  = 2048.0f; // จุดกึ่งกลาง DC ของไมค์
volatile uint16_t dac_out     = 2048;    // ค่าที่ส่งออก DAC2 (0 - 4095)
volatile float    audio_gain  = 1.5f;    // ตัวขยายเสียง (ปรับใน Live Expressions ได้)
volatile uint8_t  spk_enable  = 1;       // 1 = เปิดไมค์ออกลำโพง, 0 = เงียบ

volatile uint32_t win_sum_raw = 0;
volatile uint32_t win_sum_abs = 0;
volatile uint32_t win_cnt     = 0;

/* --- Servo MG996R หัวเพนกวิน (TIM8_CH1 ขา PB6) --- */
Servo_Handle_t head_servo = {
    .htim         = &htim8,
    .channel      = TIM_CHANNEL_1,
    .min_pulse_us = 500,    // 500 us = 0 องศา
    .max_pulse_us = 2500,   // 2500 us = 180 องศา
    .max_angle    = 180.0f
};

volatile uint8_t  servo_mode       = 2;      // 2=0->180->0 วน, 1=ตามจังหวะเสียง, 0=สั่งเอง
volatile float    servo_min_angle  = 0.0f;
volatile float    servo_max_angle  = 180.0f;
volatile float    servo_step_deg   = 4.0f;
volatile uint32_t servo_hold_ms    = 300;
volatile float    target_angle     = 0.0f;
volatile float    servo_angle      = 0.0f;

/* --- ตัวแปรจับจังหวะเสียง --- */
volatile float    sound_env        = 0.0f;
volatile float    noise_floor      = 20.0f;
volatile float    beat_threshold   = 100.0f;
volatile float    beat_ratio       = 1.6f;
volatile float    min_beat_amp     = 100.0f;
volatile uint32_t beat_cooldown_ms = 280;
volatile uint32_t beat_count       = 0;

uint32_t last_win_tick   = 0;
uint32_t last_beat_tick  = 0;
uint32_t servo_hold_tick = 0;
float    prev_env        = 0.0f;
uint8_t  bias_init       = 0;
uint8_t  sweep_state     = 0;

/* --- ตัวแปรสุ่มทรงตา --- */
volatile uint8_t  eye_auto_random = 1;
volatile uint8_t  eye_style       = 0;
volatile uint32_t eye_change_ms   = 120000;
uint8_t           eye_drawn_style = 255;
uint32_t          last_eye_tick   = 0;
uint8_t           rng_seeded      = 0;
/* USER CODE END PV */
void SystemClock_Config(void);

/* USER CODE BEGIN 0 */
/* TIM6 @ ~16 kHz: อ่านไมค์ PA0 -> สะสมค่าจังหวะ + ส่งออกลำโพง PA6 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM6) return;

    if (hadc5.Instance->ISR & ADC_ISR_OVR) {
        hadc5.Instance->ISR = ADC_ISR_OVR;
    }
    if (hadc5.Instance->ISR & ADC_ISR_EOC) {
        uint16_t s = (uint16_t)(hadc5.Instance->DR & 0x0FFFU);
        mic_raw = s;

        int32_t diff = (int32_t)s - (int32_t)mic_bias_f;
        if (diff < 0) diff = -diff;
        win_sum_raw += s;
        win_sum_abs += (uint32_t)diff;
        win_cnt++;

        if (spk_enable) {
            int32_t out = 2048 + (int32_t)(((float)s - mic_bias_f) * audio_gain);
            if (out < 0)    out = 0;
            if (out > 4095) out = 4095;
            dac_out = (uint16_t)out;
        } else {
            dac_out = 2048U;
        }
        hdac2.Instance->DHR12R1 = dac_out;
    }

    if ((hadc5.Instance->CR & ADC_CR_ADEN) &&
        !(hadc5.Instance->CR & ADC_CR_ADSTART)) {
        hadc5.Instance->CR |= ADC_CR_ADSTART;
    }
}

void Servo_SetAngle(Servo_Handle_t *dev, float angle)
{
    if (angle < 0.0f)           angle = 0.0f;
    if (angle > dev->max_angle) angle = dev->max_angle;

    uint32_t pulse_us = dev->min_pulse_us +
        (uint32_t)((angle / dev->max_angle) * (float)(dev->max_pulse_us - dev->min_pulse_us));

    __HAL_TIM_SET_COMPARE(dev->htim, dev->channel, pulse_us);
}

void Servo_Init(Servo_Handle_t *dev, float start_angle)
{
    Servo_SetAngle(dev, start_angle);
    HAL_TIM_PWM_Start(dev->htim, dev->channel);
}

static void DrawPenguinEye(ST7735_Handle_t *dev, uint8_t style)
{
    ST7735_FillScreen(dev, ST7735_BLACK);
    switch (style)
    {
        case EYE_NORMAL:
            ST7735_FillRoundRect(dev, 30, 20, 68, 88, 22, ST7735_CYAN);
            ST7735_FillCircle(dev, 48, 42, 8, ST7735_WHITE);
            ST7735_FillCircle(dev, 58, 56, 4, ST7735_WHITE);
            break;
        case EYE_HAPPY:
            ST7735_FillCircle(dev, 64, 72, 42, ST7735_CYAN);
            ST7735_FillCircle(dev, 64, 90, 34, ST7735_BLACK);
            ST7735_FillRect(dev, 16, 76, 96, 50, ST7735_BLACK);
            ST7735_FillCircle(dev, 28, 76, 5, ST7735_CYAN);
            ST7735_FillCircle(dev, 100, 76, 5, ST7735_CYAN);
            break;
        case EYE_SLEEPY:
            ST7735_FillRoundRect(dev, 26, 44, 76, 56, 24, ST7735_CYAN);
            ST7735_FillRect(dev, 20, 20, 88, 44, ST7735_BLACK);
            ST7735_FillCircle(dev, 46, 76, 4, ST7735_WHITE);
            break;
        case EYE_SURPRISED:
            ST7735_FillCircle(dev, 64, 64, 42, ST7735_CYAN);
            ST7735_FillCircle(dev, 64, 64, 20, ST7735_BLACK);
            ST7735_FillCircle(dev, 44, 44, 6, ST7735_WHITE);
            break;
        case EYE_HEART:
            ST7735_FillCircle(dev, 45, 48, 21, ST7735_RED);
            ST7735_FillCircle(dev, 83, 48, 21, ST7735_RED);
            ST7735_FillRect(dev, 45, 48, 38, 16, ST7735_RED);
            for (int16_t i = 0; i < 34; i++) {
                uint16_t hw = (uint16_t)(34 - i);
                ST7735_FillRect(dev, (uint16_t)(64 - hw), (uint16_t)(63 + i),
                                (uint16_t)(2U * hw), 1U, ST7735_RED);
            }
            ST7735_FillCircle(dev, 39, 43, 5, ST7735_WHITE);
            break;
        default:
            ST7735_FillRoundRect(dev, 30, 20, 68, 88, 22, ST7735_CYAN);
            break;
    }
}

static void DrawPenguinEyes(uint8_t style)
{
    DrawPenguinEye(&eye_left, style);
    DrawPenguinEye(&eye_right, style);
}
/* USER CODE END 0 */
int main(void)
{
  HAL_Init();
  SystemClock_Config();

  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_DAC2_Init();
  MX_SPI2_Init();
  MX_SPI3_Init();
  MX_TIM1_Init();
  MX_TIM4_Init();
  MX_USART1_UART_Init();
  MX_TIM8_Init();
  if (MX_FATFS_Init() != APP_OK) {
    Error_Handler();
  }
  MX_TIM6_Init();
  MX_ADC5_Init();

  /* USER CODE BEGIN 2 */
  HAL_Delay(500);

  /* 1. SD Card */
  memset(sd_buffer, 0, sizeof(sd_buffer));
  fres_mount = f_mount(&fs, "", 1);
  if (fres_mount == FR_OK) {
      fres_open = f_open(&fil, "test.txt", FA_READ);
      if (fres_open == FR_OK) {
          f_read(&fil, sd_buffer, sizeof(sd_buffer) - 1, &bytes_read);
          f_close(&fil);
      }
  }

  /* 2. หน้าจอคู่ ST7735 */
  lcd_status = 1;
  ST7735_Init(&eye_left);
  ST7735_Init(&eye_right);

  lcd_status = 2;
  DrawPenguinEyes(eye_style);
  eye_drawn_style = eye_style;
  last_eye_tick   = HAL_GetTick();
  lcd_status = 3;

  /* 3. เปิดไมค์ ADC1 -> DAC2 ลำโพง ผ่าน TIM6 @ ~16 kHz */
  __HAL_TIM_SET_PRESCALER(&htim6, 170U - 1U);
  __HAL_TIM_SET_AUTORELOAD(&htim6, 62U - 1U);
  htim6.Instance->EGR = TIM_EGR_UG;
  __HAL_TIM_CLEAR_FLAG(&htim6, TIM_FLAG_UPDATE);

  HAL_ADC_Start(&hadc5);
  HAL_DAC_Start(&hdac2, DAC_CHANNEL_1);
  HAL_TIM_Base_Start_IT(&htim6);

  /* 4. เปิด Servo MG996R ที่มุม 0° */
  servo_angle     = servo_min_angle;
  target_angle    = servo_min_angle;
  sweep_state     = 0;
  Servo_Init(&head_servo, servo_min_angle);
  last_win_tick   = HAL_GetTick();
  last_beat_tick  = HAL_GetTick();
  servo_hold_tick = HAL_GetTick();
  /* USER CODE END 2 */

  while (1)
  {
    uint32_t now = HAL_GetTick();

    /* 1. ดึงค่าที่ TIM6 ISR อ่านจากไมค์ มาประมวลผลทุกๆ 20 ms */
    if (((now - last_win_tick) >= 20U) && (win_cnt > 0U)) {
        __disable_irq();
        uint32_t sum_raw = win_sum_raw;
        uint32_t sum_abs = win_sum_abs;
        uint32_t cnt     = win_cnt;
        win_sum_raw = 0;
        win_sum_abs = 0;
        win_cnt     = 0;
        __enable_irq();

        float win_mean = (float)sum_raw / (float)cnt;
        float win_env  = (float)sum_abs / (float)cnt;
        sound_env      = win_env;
        last_win_tick  = now;

        if (!bias_init) {
            mic_bias_f  = win_mean;
            noise_floor = 20.0f;
            prev_env    = 0.0f;
            bias_init   = 1;
        } else {
            mic_bias_f += 0.05f * (win_mean - mic_bias_f);
            if ((uint16_t)win_env > mic_peak) mic_peak = (uint16_t)win_env;

            beat_threshold = (noise_floor * beat_ratio) + min_beat_amp;

            if ((servo_mode == 1) && (sweep_state == 0) &&
                (win_env > beat_threshold) && (win_env > prev_env) &&
                ((now - last_beat_tick) >= beat_cooldown_ms)) {
                last_beat_tick = now;
                beat_count++;
                target_angle = servo_max_angle;
                sweep_state  = 1;
            }

            if (win_env < noise_floor) noise_floor += 0.08f * (win_env - noise_floor);
            else                       noise_floor += 0.03f * (win_env - noise_floor);
            prev_env = win_env;
        }

        /* 2. ควบคุมการหมุน Servo 0° -> 180° -> 0° */
        if (servo_mode == 1 || servo_mode == 2) {
            switch (sweep_state) {
                case 0:
                    target_angle = servo_min_angle;
                    if ((servo_mode == 2) && (servo_angle == servo_min_angle) &&
                        ((now - servo_hold_tick) >= servo_hold_ms)) {
                        target_angle = servo_max_angle;
                        sweep_state  = 1;
                    }
                    break;
                case 1: target_angle = servo_max_angle; break;
                case 2:
                    target_angle = servo_max_angle;
                    if ((now - servo_hold_tick) >= servo_hold_ms) {
                        target_angle = servo_min_angle;
                        sweep_state  = 3;
                    }
                    break;
                case 3: target_angle = servo_min_angle; break;
                default: sweep_state = 0; break;
            }
        }

        float err = target_angle - servo_angle;
        if (err > servo_step_deg)       servo_angle += servo_step_deg;
        else if (err < -servo_step_deg) servo_angle -= servo_step_deg;
        else                            servo_angle  = target_angle;

        Servo_SetAngle(&head_servo, servo_angle);

        if (servo_mode == 1 || servo_mode == 2) {
            if ((sweep_state == 1) && (servo_angle == servo_max_angle)) {
                servo_hold_tick = now;
                sweep_state     = 2;
            } else if ((sweep_state == 3) && (servo_angle == servo_min_angle)) {
                servo_hold_tick = now;
                sweep_state     = 0;
            }
        }
    }

    /* 3. สุ่มเปลี่ยนทรงตา */
    if (eye_auto_random && ((now - last_eye_tick) >= eye_change_ms)) {
        if (!rng_seeded) {
            srand((unsigned int)(now ^ ((uint32_t)mic_raw << 12)));
            rng_seeded = 1;
        }
        eye_style = (uint8_t)((eye_style + 1U + ((uint32_t)rand() % (EYE_COUNT - 1U))) % EYE_COUNT);
    }

    if (eye_style >= EYE_COUNT) eye_style = 0;
    if (eye_style != eye_drawn_style) {
        DrawPenguinEyes(eye_style);
        eye_drawn_style = eye_style;
        last_eye_tick   = HAL_GetTick();
        last_win_tick   = HAL_GetTick();
    }
  }
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV4;
  RCC_OscInitStruct.PLL.PLLN = 85;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK) Error_Handler();
}

void Error_Handler(void)
{
  __disable_irq();
  while (1) {}
}
