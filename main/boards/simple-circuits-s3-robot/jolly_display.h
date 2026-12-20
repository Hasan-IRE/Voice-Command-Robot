#pragma once
#include "display/oled_display.h"
#include "application.h"
#include "nimo_face.h"
#include "mouth_audio.h"
#include <esp_timer.h>
#include <wifi_manager.h>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

class JollyDisplay : public OledDisplay {
    lv_obj_t* overlay_ = nullptr;
    lv_obj_t* canvas_ = nullptr;
    lv_obj_t* chat_ = nullptr;
    lv_obj_t* user_label_ = nullptr;
    lv_obj_t* reply_label_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    alignas(4) uint8_t pixels_[128 * 64] = {};
    NimoFace face_;
    int page_ = 0;
    uint32_t last_frame_ = 0;
    time_t last_clock_second_ = 0;
    int last_wifi_level_ = -1;
    std::string user_, reply_, last_role_;

    static bool NeedsSystemScreen(DeviceState state) {
        return state == kDeviceStateUnknown || state == kDeviceStateStarting ||
               state == kDeviceStateWifiConfiguring || state == kDeviceStateActivating ||
               state == kDeviceStateUpgrading || state == kDeviceStateAudioTesting ||
               state == kDeviceStateFatalError;
    }
    static void Tick(lv_timer_t* timer) {
        auto* self = static_cast<JollyDisplay*>(lv_timer_get_user_data(timer));
        self->Draw();
    }
    void Draw() {
        auto state = Application::GetInstance().GetDeviceState();
        if (NeedsSystemScreen(state)) {
            lv_obj_add_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
        if (page_ == 2) {
            lv_obj_add_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(chat_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(chat_, LV_OBJ_FLAG_HIDDEN);
        uint32_t now = lv_tick_get();
        float dt = last_frame_ ? std::min(0.1f, (now - last_frame_) / 1000.f) : 0.08f;
        last_frame_ = now;
        if (page_ == 0) {
            const uint32_t audio_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
            const uint32_t age = audio_ms - jolly_mouth_updated_ms.load(std::memory_order_relaxed);
            const uint32_t level = jolly_mouth_level.load(std::memory_order_relaxed);
            const float mouth = state == kDeviceStateSpeaking && age < 180 ?
                                std::min(1.f, level / 3500.f) : 0.f;
            face_.Render(pixels_, now, dt, state == kDeviceStateListening, mouth);
        } else {
            time_t current = time(nullptr);
            struct tm tm_now = {};
            char clock[12] = "--:--", date[32] = "WAIT FOR TIME", ampm[4] = "";
            // XiaoZhi's time response already applies the server-provided timezone offset.
            if (current >= 1700000000 && gmtime_r(&current, &tm_now)) {
                int hour = tm_now.tm_hour % 12;
                snprintf(clock, sizeof(clock), "%02d:%02d", hour ? hour : 12, tm_now.tm_min);
                strftime(date, sizeof(date), "%a %d %b %Y", &tm_now);
                snprintf(ampm, sizeof(ampm), "%s", tm_now.tm_hour >= 12 ? "PM" : "AM");
            }
            auto& wifi = WifiManager::GetInstance();
            int wifi_level = 0;
            if (wifi.IsConnected()) {
                int rssi = wifi.GetRssi();
                wifi_level = rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
            }
            if (current == last_clock_second_ && wifi_level == last_wifi_level_) return;
            last_clock_second_ = current;
            last_wifi_level_ = wifi_level;
            face_.RenderClock(pixels_, clock, date, ampm, wifi_level);
        }
        lv_obj_invalidate(canvas_);
    }
public:
    using OledDisplay::OledDisplay;
    void SetupUI() override {
        if (IsSetupUICalled()) return;
        OledDisplay::SetupUI();
        DisplayLockGuard lock(this);
        if (!lock) return;
        auto* screen = lv_screen_active();
        overlay_ = lv_obj_create(screen);
        lv_obj_set_size(overlay_, 128, 64);
        lv_obj_set_pos(overlay_, 0, 0);
        lv_obj_set_style_bg_color(overlay_, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(overlay_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(overlay_, 0, 0);
        lv_obj_set_style_radius(overlay_, 0, 0);
        lv_obj_set_style_pad_all(overlay_, 0, 0);
        lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_SCROLLABLE);
        canvas_ = lv_canvas_create(overlay_);
        lv_canvas_set_buffer(canvas_, pixels_, 128, 64, LV_COLOR_FORMAT_L8);
        lv_obj_set_pos(canvas_, 0, 0);
        chat_ = lv_obj_create(overlay_);
        lv_obj_set_size(chat_, 128, 64);
        lv_obj_set_pos(chat_, 0, 0);
        lv_obj_set_style_bg_color(chat_, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(chat_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(chat_, 0, 0);
        lv_obj_set_style_radius(chat_, 0, 0);
        lv_obj_set_style_pad_all(chat_, 2, 0);
        lv_obj_remove_flag(chat_, LV_OBJ_FLAG_SCROLLABLE);
        user_label_ = lv_label_create(chat_);
        reply_label_ = lv_label_create(chat_);
        for (auto* label : {user_label_, reply_label_}) {
            lv_obj_set_width(label, 124);
            lv_obj_set_style_text_color(label, lv_color_black(), 0);
            lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
        }
        lv_obj_set_pos(user_label_, 0, 2);
        lv_obj_set_pos(reply_label_, 0, 33);
        lv_label_set_text(user_label_, "You: --");
        lv_label_set_text(reply_label_, "Jolly: --");
        lv_obj_add_flag(chat_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
        // The I2C OLED cannot sustain 120 full frames/s. Target 40 updates/s;
        // LVGL and the OLED will display as many as the bus can complete.
        lv_timer_set_period(lv_display_get_refr_timer(display_), 25);
        timer_ = lv_timer_create(Tick, 25, this);
    }
    void NextPage() {
        DisplayLockGuard lock(this);
        if (!lock || !overlay_) return;
        page_ = (page_ + 1) % 3;
        last_clock_second_ = 0;
        Draw();
    }
    void SetChatMessage(const char* role, const char* text) override {
        if (!role || !text) return;
        OledDisplay::SetChatMessage(role, text);
        if (!*text || (strcmp(role, "user") && strcmp(role, "assistant"))) return;
        DisplayLockGuard lock(this);
        if (!lock) return;
        if (!strcmp(role, "user")) {
            user_ = text;
            reply_.clear();
        } else {
            if (user_.empty()) return; // Ignore the startup wake-word hint.
            if (last_role_ == "assistant" && reply_.size() < 200) reply_ += " ";
            else reply_.clear();
            reply_ += text;
            if (reply_.size() > 240) reply_.erase(0, reply_.size() - 240);
        }
        last_role_ = role;
        if (user_label_) lv_label_set_text(user_label_, ("You: " + user_).c_str());
        if (reply_label_) lv_label_set_text(reply_label_, ("Jolly: " + reply_).c_str());
    }
};
