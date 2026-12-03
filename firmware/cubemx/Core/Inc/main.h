/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "clock_fallback.h"
/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */
/* LSE fallback (port/clock_fallback.c). CubeMX generates SystemClock_Config()
   and HAL_RTC_MspInit() for the 32.768 kHz crystal; without it (X3 is not
   fitted on most STM32F4DISCOVERY boards) they would stop in Error_Handler.
   These two names are used only by that generated code, which includes
   main.h; they now follow clk_lse_probe(), run before SystemClock_Config().
   The HAL driver sources do not include main.h and keep the original values.
   Kept in a USER CODE section so it survives "Generate Code". */
#undef  RCC_LSE_ON
#define RCC_LSE_ON               (clk_lse_state())
#undef  RCC_RTCCLKSOURCE_LSE
#define RCC_RTCCLKSOURCE_LSE     (clk_rtc_source())
/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define TAMPER_Pin GPIO_PIN_13
#define TAMPER_GPIO_Port GPIOC
#define V24_SENSE_Pin GPIO_PIN_0
#define V24_SENSE_GPIO_Port GPIOA
#define EXP_U2_TX_Pin GPIO_PIN_2
#define EXP_U2_TX_GPIO_Port GPIOA
#define EXP_U2_RX_Pin GPIO_PIN_3
#define EXP_U2_RX_GPIO_Port GPIOA
#define W5500_CS_Pin GPIO_PIN_4
#define W5500_CS_GPIO_Port GPIOA
#define W5500_SCK_Pin GPIO_PIN_5
#define W5500_SCK_GPIO_Port GPIOA
#define W5500_MISO_Pin GPIO_PIN_6
#define W5500_MISO_GPIO_Port GPIOA
#define W5500_MOSI_Pin GPIO_PIN_7
#define W5500_MOSI_GPIO_Port GPIOA
#define W5500_INT_Pin GPIO_PIN_4
#define W5500_INT_GPIO_Port GPIOC
#define W5500_RST_Pin GPIO_PIN_5
#define W5500_RST_GPIO_Port GPIOC
#define IN1_Pin GPIO_PIN_8
#define IN1_GPIO_Port GPIOE
#define IN2_Pin GPIO_PIN_9
#define IN2_GPIO_Port GPIOE
#define IN3_Pin GPIO_PIN_10
#define IN3_GPIO_Port GPIOE
#define IN4_Pin GPIO_PIN_11
#define IN4_GPIO_Port GPIOE
#define IN5_Pin GPIO_PIN_12
#define IN5_GPIO_Port GPIOE
#define IN6_Pin GPIO_PIN_13
#define IN6_GPIO_Port GPIOE
#define IN7_Pin GPIO_PIN_14
#define IN7_GPIO_Port GPIOE
#define IN8_Pin GPIO_PIN_15
#define IN8_GPIO_Port GPIOE
#define FLASH_CS_Pin GPIO_PIN_12
#define FLASH_CS_GPIO_Port GPIOB
#define FLASH_SCK_Pin GPIO_PIN_13
#define FLASH_SCK_GPIO_Port GPIOB
#define FLASH_MISO_Pin GPIO_PIN_14
#define FLASH_MISO_GPIO_Port GPIOB
#define FLASH_MOSI_Pin GPIO_PIN_15
#define FLASH_MOSI_GPIO_Port GPIOB
#define EXP_U3_TX_Pin GPIO_PIN_8
#define EXP_U3_TX_GPIO_Port GPIOD
#define EXP_U3_RX_Pin GPIO_PIN_9
#define EXP_U3_RX_GPIO_Port GPIOD
#define EXP_GPIO1_Pin GPIO_PIN_10
#define EXP_GPIO1_GPIO_Port GPIOD
#define EXP_GPIO2_Pin GPIO_PIN_11
#define EXP_GPIO2_GPIO_Port GPIOD
#define LED_RUN_Pin GPIO_PIN_12
#define LED_RUN_GPIO_Port GPIOD
#define LED_LINK_Pin GPIO_PIN_13
#define LED_LINK_GPIO_Port GPIOD
#define LED_SERVER_Pin GPIO_PIN_14
#define LED_SERVER_GPIO_Port GPIOD
#define LED_ERROR_Pin GPIO_PIN_15
#define LED_ERROR_GPIO_Port GPIOD
#define DBG_TX_Pin GPIO_PIN_9
#define DBG_TX_GPIO_Port GPIOA
#define DBG_RX_Pin GPIO_PIN_10
#define DBG_RX_GPIO_Port GPIOA
#define BTN_FACTORY_Pin GPIO_PIN_0
#define BTN_FACTORY_GPIO_Port GPIOD
#define WDI_Pin GPIO_PIN_1
#define WDI_GPIO_Port GPIOD
#define I2C1_SCL_Pin GPIO_PIN_6
#define I2C1_SCL_GPIO_Port GPIOB
#define I2C1_SDA_Pin GPIO_PIN_7
#define I2C1_SDA_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
