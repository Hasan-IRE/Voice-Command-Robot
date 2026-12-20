#pragma once
#include "jolly_rgb_mood.h"
#include "mcp_server.h"
#include <driver/gpio.h>

#ifndef JOLLY_RGB_GPIO
#define JOLLY_RGB_GPIO GPIO_NUM_43
#endif
#include <led_strip.h>
#include <esp_timer.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>
#include <string>

class JollyRgb {
    struct State { bool on = true; int brightness = 35, r = 255, g = 120, b = 20, period = 2000; std::string mode = "mood"; } state_;
    std::mutex mutex_;
    led_strip_handle_t strip_ = nullptr;
    bool ready_ = false;
    static void Task(void* arg) { static_cast<JollyRgb*>(arg)->Run(); }
    void Run() {
        int last = -1;
        for (;;) {
            State s; { std::lock_guard<std::mutex> lock(mutex_); s = state_; }
            uint64_t ms = esp_timer_get_time() / 1000;
            int r=s.r,g=s.g,b=s.b;
            if (s.mode == "mood") {
                static constexpr int palette[][3] = {{30,160,255},{255,160,20},{255,100,100},{170,80,255},{255,25,10},{255,100,180},{30,200,90},{30,180,200},{100,100,255},{160,60,255},{255,180,20},{40,160,255},{120,60,255},{255,100,80},{70,210,130},{200,130,255},{255,170,40}};
                int mood = std::clamp(jolly_rgb_mood.load(std::memory_order_relaxed),0,16);
                r=palette[mood][0]; g=palette[mood][1]; b=palette[mood][2];
                float pulse = 0.65f + 0.35f * (0.5f + 0.5f * sinf(ms * 0.0015f));
                r*=pulse; g*=pulse; b*=pulse;
            } else if (s.mode == "rainbow" || s.mode == "ambience") {
                int cycle = s.mode == "ambience" ? std::max(s.period, 6000) : s.period;
                int h = (ms % cycle) * 1536 / cycle, x = h % 256;
                switch(h / 256) { case 0:r=255;g=x;b=0;break; case 1:r=255-x;g=255;b=0;break; case 2:r=0;g=255;b=x;break; case 3:r=0;g=255-x;b=255;break; case 4:r=x;g=0;b=255;break; default:r=255;g=0;b=255-x; }
            } else if (s.mode == "blink") { if ((ms % s.period) >= unsigned(s.period / 2)) r=g=b=0;
            } else if (s.mode == "breathe") { float v=0.5f-0.5f*cosf(6.2831853f*(ms%s.period)/s.period); r*=v;g*=v;b*=v;
            } else if (s.mode == "police" || s.mode == "ambulance") {
                int phase=(ms % s.period)*8/s.period; bool flash=(phase%2)==0;
                r=flash && (phase<4 || s.mode=="ambulance") ? 255 : 0; g=flash && phase>=4 && s.mode=="ambulance" ? 255 : 0; b=flash && phase>=4 ? 255 : 0;
            }
            if(!s.on) r=g=b=0;
            r=r*s.brightness/100; g=g*s.brightness/100; b=b*s.brightness/100;
            int rgb=(r<<16)|(g<<8)|b;
            if(rgb!=last) { led_strip_set_pixel(strip_,0,r,g,b); led_strip_refresh(strip_); last=rgb; }
            vTaskDelay(pdMS_TO_TICKS(40));
        }
    }
    std::string Result(const char* success) const { return ready_ ? success : "LED unavailable: initialization failed."; }
public:
    void Initialize() {
        led_strip_config_t cfg={}; cfg.strip_gpio_num=JOLLY_RGB_GPIO; cfg.max_leds=1; cfg.color_component_format=LED_STRIP_COLOR_COMPONENT_FMT_GRB; cfg.led_model=LED_MODEL_WS2812;
        led_strip_rmt_config_t rmt={}; rmt.resolution_hz=10000000;
        esp_err_t err=led_strip_new_rmt_device(&cfg,&rmt,&strip_);
        if(err==ESP_OK) { ready_=xTaskCreate(Task,"jolly_rgb",3072,this,3,nullptr)==pdPASS; if(!ready_) { led_strip_del(strip_); strip_=nullptr; } }
        if(!ready_) ESP_LOGE("JollyRgb","LED initialization failed: %s",esp_err_to_name(err));
        auto& m=McpServer::GetInstance();
        m.AddTool("self.rgb.set_color", "Set the RGB LED to an exact solid color using red, green and blue values 0 to 255. Use standard RGB values for named colors; preserves brightness and turns the LED on.", PropertyList({Property("red",kPropertyTypeInteger,0,255),Property("green",kPropertyTypeInteger,0,255),Property("blue",kPropertyTypeInteger,0,255)}), [this](const PropertyList& p)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); state_.r=p["red"].value<int>(); state_.g=p["green"].value<int>(); state_.b=p["blue"].value<int>(); state_.mode="solid"; state_.on=true; return Result("Solid color set."); });
        m.AddTool("self.rgb.set_brightness", "Set RGB LED brightness as a percentage from 0 to 100.",PropertyList({Property("percent",kPropertyTypeInteger,0,100)}),[this](const PropertyList& p)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); state_.brightness=p["percent"].value<int>(); return Result("Brightness set."); });
        m.AddTool("self.rgb.turn_on", "Turn the RGB LED on, restoring its current color or pattern.",PropertyList(),[this](const PropertyList&)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); state_.on=true; return Result("LED on."); });
        m.AddTool("self.rgb.turn_off", "Turn the RGB LED off until asked to turn it on or change its color or pattern.",PropertyList(),[this](const PropertyList&)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); state_.on=false; return Result("LED off."); });
        m.AddTool("self.rgb.set_mode", "Set LED effect: mood (automatically follows Jolly's face), rainbow, blink, breathe, police (red/blue), ambulance (red/white), ambience (slow colors), or solid. Blink and breathe use the last selected color. Each effect uses the one LED. Turns it on.",PropertyList({Property("mode",kPropertyTypeString)}),[this](const PropertyList& p)->ReturnValue { std::string mode=p["mode"].value<std::string>(); for(char& c:mode) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c))); if(mode!="mood"&&mode!="rainbow"&&mode!="blink"&&mode!="breathe"&&mode!="police"&&mode!="ambulance"&&mode!="ambience"&&mode!="solid") return std::string("Unknown mode. Choose mood, rainbow, blink, breathe, police, ambulance, ambience or solid."); std::lock_guard<std::mutex> l(mutex_); state_.mode=mode; state_.on=true; return Result("LED effect set."); });
        m.AddTool("self.rgb.set_speed", "Set the LED animation cycle duration in milliseconds, from 100 to 10000; shorter is faster.",PropertyList({Property("period_ms",kPropertyTypeInteger,100,10000)}),[this](const PropertyList& p)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); state_.period=p["period_ms"].value<int>(); return Result("Animation speed set."); });
        m.AddTool("self.rgb.status", "Report the RGB LED power, brightness, effect and selected RGB color.",PropertyList(),[this](const PropertyList&)->ReturnValue { std::lock_guard<std::mutex> l(mutex_); if(!ready_) return std::string("LED unavailable."); return std::string(state_.on?"on":"off")+", mode="+state_.mode+", brightness="+std::to_string(state_.brightness)+"%, RGB="+std::to_string(state_.r)+","+std::to_string(state_.g)+","+std::to_string(state_.b); });
    }
};
