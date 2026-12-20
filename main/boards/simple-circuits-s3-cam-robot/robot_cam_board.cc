#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/oled_display.h"
#include "esp32_camera.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "led/single_led.h"
#include "assets/lang_config.h"

#include "../simple-circuits-s3-robot/jolly_display.h"
#include "../simple-circuits-s3-robot/jolly_rgb.h"
#include "../simple-circuits-s3-robot/mouth_audio.h"
#include "../simple-circuits-s3-robot/robot.h"
#include "camera_web_server.h"

#include <driver/i2c_master.h>
#include <esp_event.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#ifdef SH1106
#include <esp_lcd_panel_sh1106.h>
#endif

#define TAG "RobotCamWifiBoard"

class RobotCamAudioCodec : public NoAudioCodecDuplex {
protected:
    int Write(const int16_t* data, int samples) override {
        int64_t total = 0;
        for (int i = 0; i < samples; ++i) {
            total += data[i] < 0 ? -int(data[i]) : int(data[i]);
        }
        const uint32_t mean = samples > 0 ? total / samples : 0;
        jolly_mouth_level.store(mean, std::memory_order_relaxed);
        jolly_mouth_updated_ms.store(static_cast<uint32_t>(esp_timer_get_time() / 1000), std::memory_order_relaxed);
        return NoAudioCodecDuplex::Write(data, samples);
    }

    int Read(int16_t* data, int samples) override {
        std::vector<int32_t> raw(samples);
        size_t bytes_read = 0;
        if (i2s_channel_read(rx_handle_, raw.data(), samples * sizeof(int32_t), &bytes_read, 200) !=
            ESP_OK) {
            return 0;
        }
        int n = bytes_read / sizeof(int32_t);
        int32_t peak = 0;
        int64_t sum_abs = 0;
        for (int i = 0; i < n; ++i) {
            int32_t value = raw[i] >> 14;
            if (value > INT16_MAX) {
                value = INT16_MAX;
            } else if (value < -INT16_MAX) {
                value = -INT16_MAX;
            }
            data[i] = static_cast<int16_t>(value);
            const int32_t abs_v = value < 0 ? -value : value;
            sum_abs += abs_v;
            if (abs_v > peak) {
                peak = abs_v;
            }
        }
        if (n > 0) {
            jolly_mic_mean.store(static_cast<int32_t>(sum_abs / n), std::memory_order_relaxed);
        }
        int32_t prev = jolly_mic_peak.load(std::memory_order_relaxed);
        while (peak > prev &&
               !jolly_mic_peak.compare_exchange_weak(prev, peak, std::memory_order_relaxed)) {
        }
        return n;
    }

public:
    using NoAudioCodecDuplex::NoAudioCodecDuplex;
};

class RobotCamWifiBoard : public WifiBoard {
private:
    i2c_master_bus_handle_t display_i2c_bus_ = nullptr;
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    Display* display_ = nullptr;
    JollyDisplay* jolly_display_ = nullptr;
    Esp32Camera* camera_ = nullptr;
    Button boot_button_;
    Button touch_button_;
    Robot robot_;
    JollyRgb rgb_;
    CameraWebServer camera_web_;

    void InitializeDisplayI2c() {
        i2c_master_bus_config_t bus_config = {
            .i2c_port = (i2c_port_t)0,
            .sda_io_num = DISPLAY_SDA_PIN,
            .scl_io_num = DISPLAY_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &display_i2c_bus_));
    }

    void InitializeSsd1306Display() {
        uint8_t oled_addr = 0x3C;
        if (i2c_master_probe(display_i2c_bus_, 0x3C, 50) == ESP_OK) {
            oled_addr = 0x3C;
        } else if (i2c_master_probe(display_i2c_bus_, 0x3D, 50) == ESP_OK) {
            oled_addr = 0x3D;
        } else {
            ESP_LOGW(TAG, "No OLED detected at 0x3C or 0x3D on SDA=%d SCL=%d", DISPLAY_SDA_PIN, DISPLAY_SCL_PIN);
        }
        ESP_LOGI(TAG, "Using OLED I2C address 0x%02X", oled_addr);

        esp_lcd_panel_io_i2c_config_t io_config = {
            .dev_addr = oled_addr,
            .scl_speed_hz = 400 * 1000,
            .control_phase_bytes = 1,
            .dc_bit_offset = 6,
            .lcd_cmd_bits = 8,
            .lcd_param_bits = 8,
            .on_color_trans_done = nullptr,
            .user_ctx = nullptr,
            .flags = {
                .dc_low_on_data = 0,
                .disable_control_phase = 0,
            },
        };

        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(display_i2c_bus_, &io_config, &panel_io_));

        ESP_LOGI(TAG, "Install OLED display driver");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = GPIO_NUM_NC;
        panel_config.bits_per_pixel = 1;

        esp_lcd_panel_ssd1306_config_t ssd1306_config = {
            .height = static_cast<uint8_t>(DISPLAY_HEIGHT),
        };
        panel_config.vendor_config = &ssd1306_config;

#ifdef SH1106
        ESP_ERROR_CHECK(esp_lcd_new_panel_sh1106(panel_io_, &panel_config, &panel_));
#else
        ESP_ERROR_CHECK(esp_lcd_new_panel_ssd1306(panel_io_, &panel_config, &panel_));
#endif
        ESP_LOGI(TAG, "OLED display driver installed");

        ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_));
        if (esp_lcd_panel_init(panel_) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize display");
            display_ = new NoDisplay();
            return;
        }
        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_, false));

        ESP_LOGI(TAG, "Turning display on");
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

        jolly_display_ = new JollyDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
        display_ = jolly_display_;
    }

    void InitializeCamera() {
        camera_config_t config = {};
        config.pin_d0 = CAMERA_PIN_D0;
        config.pin_d1 = CAMERA_PIN_D1;
        config.pin_d2 = CAMERA_PIN_D2;
        config.pin_d3 = CAMERA_PIN_D3;
        config.pin_d4 = CAMERA_PIN_D4;
        config.pin_d5 = CAMERA_PIN_D5;
        config.pin_d6 = CAMERA_PIN_D6;
        config.pin_d7 = CAMERA_PIN_D7;
        config.pin_xclk = CAMERA_PIN_XCLK;
        config.pin_pclk = CAMERA_PIN_PCLK;
        config.pin_vsync = CAMERA_PIN_VSYNC;
        config.pin_href = CAMERA_PIN_HREF;
        config.pin_sccb_sda = CAMERA_PIN_SIOD;
        config.pin_sccb_scl = CAMERA_PIN_SIOC;
        config.sccb_i2c_port = 1;  // Use I2C port 1 so it does not collide with OLED on I2C port 0.
        config.pin_pwdn = CAMERA_PIN_PWDN;
        config.pin_reset = CAMERA_PIN_RESET;
        config.xclk_freq_hz = XCLK_FREQ_HZ;
        config.pixel_format = PIXFORMAT_RGB565;
        config.frame_size = FRAMESIZE_VGA;
        config.jpeg_quality = 12;
        config.fb_count = 2;
        config.fb_location = CAMERA_FB_IN_PSRAM;
        config.grab_mode = CAMERA_GRAB_LATEST;
        camera_ = new Esp32Camera(config);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                camera_web_.Stop();
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        boot_button_.OnLongPress([this]() {
            camera_web_.Stop();
            EnterWifiConfigMode();
        });
        touch_button_.OnClick([this]() { robot_.ToggleRoaming(); });
        touch_button_.OnDoubleClick([this]() {
            if (jolly_display_) {
                jolly_display_->NextPage();
            }
        });
    }

public:
    RobotCamWifiBoard()
        : boot_button_(BOOT_BUTTON_GPIO, false, 5000), touch_button_(TOUCH_BUTTON_GPIO, true) {
        robot_.Initialize();
        rgb_.Initialize();
        InitializeDisplayI2c();
        InitializeSsd1306Display();
        InitializeCamera();
        InitializeButtons();
    }

    virtual void StartNetwork() override {
        WifiBoard::StartNetwork();
        esp_event_handler_register(
            IP_EVENT, IP_EVENT_STA_GOT_IP,
            [](void* arg, esp_event_base_t, int32_t, void*) {
                auto* self = static_cast<RobotCamWifiBoard*>(arg);
                self->camera_web_.Start(self->camera_, &self->robot_);
            },
            this);
        esp_event_handler_register(
            WIFI_EVENT, WIFI_EVENT_AP_START,
            [](void* arg, esp_event_base_t, int32_t, void*) {
                auto* self = static_cast<RobotCamWifiBoard*>(arg);
                self->camera_web_.Stop();
            },
            this);
    }

    virtual void SetPowerSaveLevel(PowerSaveLevel level) override {
        // Keep Wi-Fi responsive so the camera web dashboard does not stall or drop on mobile
        // hotspots.
        (void)level;
        WifiBoard::SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
    }

    virtual Led* GetLed() override { return WifiBoard::GetLed(); }

    virtual AudioCodec* GetAudioCodec() override {
        static RobotCamAudioCodec audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
                                              AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS,
                                              AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Camera* GetCamera() override {
        return camera_;
    }
};

DECLARE_BOARD(RobotCamWifiBoard);
