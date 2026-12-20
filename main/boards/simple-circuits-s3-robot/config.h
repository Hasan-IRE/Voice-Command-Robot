#pragma once
#include <driver/gpio.h>
#define AUDIO_INPUT_SAMPLE_RATE 16000
#define AUDIO_OUTPUT_SAMPLE_RATE 16000
#define AUDIO_I2S_GPIO_BCLK GPIO_NUM_8
#define AUDIO_I2S_GPIO_WS GPIO_NUM_9
#define AUDIO_I2S_GPIO_DIN GPIO_NUM_10
#define AUDIO_I2S_GPIO_DOUT GPIO_NUM_11
#define BOOT_BUTTON_GPIO GPIO_NUM_0
#define DISPLAY_SDA_PIN GPIO_NUM_1
#define DISPLAY_SCL_PIN GPIO_NUM_2
#define DISPLAY_WIDTH 128
#define DISPLAY_HEIGHT 64
#define DISPLAY_MIRROR_X false
#define DISPLAY_MIRROR_Y false
#define SH1106
// Set only after verifying both sensor signals and wheel directions physically.
#define ROBOT_SENSORS_VERIFIED 1
#define ROBOT_FRONT_DETECTED_LEVEL 0
#define ROBOT_FLOOR_DETECTED_LEVEL 0
#define ROBOT_REVERSE_LEFT 0
#define ROBOT_REVERSE_RIGHT 1
