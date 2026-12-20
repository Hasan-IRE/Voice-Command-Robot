#pragma once
#ifndef _BOARD_CONFIG_H_
#include "config.h"
#endif
#include "edge_expression.h"
#include "mouth_audio.h"
#include "mcp_server.h"
#include <atomic>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>

#ifndef ROBOT_MOTOR_LEFT_FWD_GPIO
#define ROBOT_MOTOR_LEFT_FWD_GPIO GPIO_NUM_4
#endif
#ifndef ROBOT_MOTOR_LEFT_REV_GPIO
#define ROBOT_MOTOR_LEFT_REV_GPIO GPIO_NUM_5
#endif
#ifndef ROBOT_MOTOR_RIGHT_FWD_GPIO
#define ROBOT_MOTOR_RIGHT_FWD_GPIO GPIO_NUM_6
#endif
#ifndef ROBOT_MOTOR_RIGHT_REV_GPIO
#define ROBOT_MOTOR_RIGHT_REV_GPIO GPIO_NUM_7
#endif
#ifndef ROBOT_FRONT_SENSOR_GPIO
#define ROBOT_FRONT_SENSOR_GPIO GPIO_NUM_12
#endif
#ifndef ROBOT_FLOOR_SENSOR_GPIO
#define ROBOT_FLOOR_SENSOR_GPIO GPIO_NUM_13
#endif
#ifndef ROBOT_AUTO_START
#define ROBOT_AUTO_START 0
#endif
#ifndef ROBOT_IR_DIRECT_CONTROL
#define ROBOT_IR_DIRECT_CONTROL 0
#endif
#ifndef ROBOT_HAS_FLOOR_SENSOR
#define ROBOT_HAS_FLOOR_SENSOR 1
#endif

class Robot {
    std::atomic<bool> roaming_{false};
    std::atomic<bool> edge_{false};
    bool task_ready_ = false;
    static constexpr gpio_num_t pins_[4] = {
        ROBOT_MOTOR_LEFT_FWD_GPIO,
        ROBOT_MOTOR_LEFT_REV_GPIO,
        ROBOT_MOTOR_RIGHT_FWD_GPIO,
        ROBOT_MOTOR_RIGHT_REV_GPIO,
    };
    static void Motors(int left, int right) {
        if (ROBOT_REVERSE_LEFT)
            left = -left;
        if (ROBOT_REVERSE_RIGHT)
            right = -right;
        static int last_left = 2, last_right = 2;
        if (last_left == left && last_right == right)
            return;
        // Both low before changing direction; coast on stop.
        for (auto pin : pins_)
            gpio_set_level(pin, 0);
        const int in1 = left > 0 ? 1 : 0;
        const int in2 = left < 0 ? 1 : 0;
        const int in3 = right > 0 ? 1 : 0;
        const int in4 = right < 0 ? 1 : 0;
        if (in1)
            gpio_set_level(pins_[0], 1);
        if (in2)
            gpio_set_level(pins_[1], 1);
        if (in3)
            gpio_set_level(pins_[2], 1);
        if (in4)
            gpio_set_level(pins_[3], 1);
        ESP_LOGI("Robot", "Motors output: IN1=%d IN2=%d IN3=%d IN4=%d", in1, in2, in3, in4);
        last_left = left;
        last_right = right;
    }
    static void Task(void* arg) {
        auto* self = static_cast<Robot*>(arg);
        enum class Motion {
            Idle,
            Forward,
            WaitBeforeReverse,
            Reverse,
            EdgeMargin,
            WaitClear,
            WaitBeforeTurn,
            Turn,
            Pause
        };
        enum class Reason { None, Obstacle, Edge };
        Reason reason = Reason::None;
#if !ROBOT_IR_DIRECT_CONTROL
        Motion state = Motion::Idle;
        bool edge_turn = false;
        int64_t started = 0, deadline = 0, next_change = 0;
        int turn_dir = 1;
        auto now_ms = []() -> int64_t { return esp_timer_get_time() / 1000; };
        auto choose_next = [&]() { next_change = now_ms() + 25000 + esp_random() % 30001; };
        auto begin_recovery = [&](Reason why, int64_t now) {
            Motors(0, 0);
            reason = why;
            state = Motion::WaitBeforeReverse;
            started = now;
            if (why == Reason::Edge) {
                self->edge_ = true;
                edge_turn = true;
                jolly_edge_expression.store(1);
            } else {
                edge_turn = false;
                jolly_edge_expression.store(0);
            }
            ESP_LOGW("Robot", "%s detected: stopping before recovery",
                     why == Reason::Edge ? "No floor" : "Obstacle");
        };
#endif
        int report_ticks = 0;
        int prev_front = -1, prev_floor = -1;
        while (true) {
#if !ROBOT_IR_DIRECT_CONTROL
            const int64_t now = now_ms();
#endif
            const int front_level = gpio_get_level(ROBOT_FRONT_SENSOR_GPIO);
            const int floor_level = gpio_get_level(ROBOT_FLOOR_SENSOR_GPIO);
            const bool floor =
                ROBOT_HAS_FLOOR_SENSOR ? (floor_level == ROBOT_FLOOR_DETECTED_LEVEL) : true;
            const bool obstacle = front_level == ROBOT_FRONT_DETECTED_LEVEL;
            if (++report_ticks >= 100 || front_level != prev_front || floor_level != prev_floor) {
                report_ticks = 0;
                prev_front = front_level;
                prev_floor = floor_level;
                const int32_t mic_peak = jolly_mic_peak.exchange(0, std::memory_order_relaxed);
                const int32_t mic_mean = jolly_mic_mean.exchange(0, std::memory_order_relaxed);
                ESP_LOGI("Robot",
                         "front_gpio=%d floor_gpio=%d roaming=%d mic_peak=%ld mic_mean=%ld",
                         front_level, floor_level, self->roaming_.load(),
                         static_cast<long>(mic_peak), static_cast<long>(mic_mean));
            }
            if (!self->roaming_) {
                Motors(0, 0);
#if !ROBOT_IR_DIRECT_CONTROL
                state = Motion::Idle;
                edge_turn = false;
#endif
                jolly_edge_expression.store(0);
                reason = Reason::None;
            } else {
#if ROBOT_IR_DIRECT_CONTROL
                if (!floor) {
                    Motors(0, 0);
                    self->edge_ = true;
                    jolly_edge_expression.store(1);
                    if (reason != Reason::Edge) {
                        reason = Reason::Edge;
                        ESP_LOGW("Robot", "No floor detected (floor_gpio=%d): stopping motors",
                                 gpio_get_level(ROBOT_FLOOR_SENSOR_GPIO));
                    }
                } else if (obstacle) {
                    Motors(0, 0);
                    jolly_edge_expression.store(0);
                    if (reason != Reason::Obstacle) {
                        reason = Reason::Obstacle;
                        ESP_LOGW("Robot", "Obstacle detected (front_gpio=%d): stopping motors",
                                 gpio_get_level(ROBOT_FRONT_SENSOR_GPIO));
                    }
                } else {
                    jolly_edge_expression.store(0);
                    if (reason != Reason::None) {
                        ESP_LOGI("Robot", "Path clear: moving forward");
                        reason = Reason::None;
                    }
                    Motors(1, 1);
                }
#else
                if (state == Motion::Idle) {
                    state = Motion::Forward;
                    choose_next();
                }
                // Floor loss takes priority over every maneuver, including turning.
                if (!floor && reason != Reason::Edge) {
                    begin_recovery(Reason::Edge, now);
                } else if (floor && obstacle && state != Motion::Reverse &&
                           state != Motion::WaitBeforeReverse && state != Motion::WaitClear && reason != Reason::Edge &&
                           state != Motion::WaitBeforeTurn) {
                    begin_recovery(Reason::Obstacle, now);
                }
                switch (state) {
                case Motion::Idle: Motors(0, 0); break;
                case Motion::Forward:
                    reason = Reason::None;
                    if (now >= next_change) {
                        Motors(0, 0);
                        if (esp_random() % 4 == 0) {
                            state = Motion::Pause;
                            deadline = now + 500 + esp_random() % 1001;
                        } else {
                            state = Motion::WaitBeforeTurn;
                            started = now;
                        }
                    } else Motors(1, 1);
                    break;
                case Motion::WaitBeforeReverse:
                    Motors(0, 0);
                    if (now - started >= 80) { state = Motion::Reverse; started = now; }
                    break;
                case Motion::Reverse: {
                    const bool recovered = reason == Reason::Edge ? floor : !obstacle;
                    if (reason == Reason::Obstacle && !floor) {
                        begin_recovery(Reason::Edge, now);
                    } else if (reason == Reason::Edge && recovered) {
                        state = Motion::EdgeMargin;
                        deadline = now + 1000;
                        ESP_LOGI("Robot", "Floor detected; backing up one more second");
                    } else if (now - started >= 180 && recovered) {
                        Motors(0, 0);
                        state = Motion::WaitBeforeTurn;
                        started = now;
                    } else if (now - started >= (reason == Reason::Edge ? 700 : 1800)) {
                        Motors(0, 0);
                        state = Motion::WaitClear;
                        started = 0;
                        ESP_LOGW("Robot", "Recovery paused until sensor clears");
                    } else Motors(-1, -1);
                    break;
                }
                case Motion::EdgeMargin:
                    if (!floor) {
                        Motors(0, 0);
                        state = Motion::WaitClear;
                        started = 0;
                        ESP_LOGW("Robot", "Floor lost during margin; waiting");
                    } else if (now >= deadline) {
                        Motors(0, 0);
                        state = Motion::WaitBeforeTurn;
                        started = now;
                    } else Motors(-1, -1);
                    break;
                case Motion::WaitClear: {
                    Motors(0, 0);
                    bool clear = floor && !obstacle;
                    if (!clear) started = 0;
                    else if (started == 0) started = now;
                    else if (now - started >= 200) {
                        if (reason == Reason::Edge) {
                            ESP_LOGI("Robot", "Sensors clear; backing up one more second");
                            state = Motion::EdgeMargin;
                            deadline = now + 1000;
                        } else {
                            ESP_LOGI("Robot", "Sensors clear; resuming with a turn");
                            state = Motion::WaitBeforeTurn;
                            started = now;
                        }
                    }
                    break;
                }
                case Motion::WaitBeforeTurn:
                    Motors(0, 0);
                    if (!floor) begin_recovery(Reason::Edge, now);
                    else if (reason == Reason::Obstacle && obstacle) begin_recovery(Reason::Obstacle, now);
                    else if (now - started >= 80) {
                        turn_dir = esp_random() % 2 ? 1 : -1;
                        // Time-based, approximate angles: calibration depends on wheels and surface.
                        deadline = now + (esp_random() % 3 == 0 ? 1400 : 700);
                        state = Motion::Turn;
                        reason = Reason::None;
                    }
                    break;
                case Motion::Turn:
                    if (!floor) begin_recovery(Reason::Edge, now);
                    else if (obstacle) begin_recovery(Reason::Obstacle, now);
                    else if (now >= deadline) {
                        Motors(0, 0); state = Motion::Forward; choose_next();
                        if (edge_turn) {
                            jolly_relief_until_ms.store(now + 2500);
                            jolly_edge_expression.store(2);
                            edge_turn = false;
                        }
                    }
                    else Motors(turn_dir, -turn_dir);
                    break;
                case Motion::Pause:
                    Motors(0, 0);
                    if (now >= deadline) { state = Motion::Forward; choose_next(); }
                    break;
                }
#endif
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

public:
    void StopIfMoving() {
        if (roaming_.exchange(false))
            ESP_LOGI("Robot", "Movement stopped by touch");
    }
    bool IsRoaming() const { return roaming_.load(); }
    bool SetRoaming(bool enable) {
        if (enable && (!task_ready_ || !ROBOT_SENSORS_VERIFIED))
            return false;
        if (enable) {
            edge_ = false;
        }
        roaming_ = enable;
        ESP_LOGI("Robot", "Movement %s", enable ? "started" : "stopped");
        return roaming_.load();
    }
    bool ToggleRoaming() { return SetRoaming(!roaming_.load()); }
    void Initialize() {
        for (auto pin : pins_) {
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_OUTPUT);
            gpio_set_level(pin, 0);
        }
        for (auto pin : {ROBOT_FRONT_SENSOR_GPIO, ROBOT_FLOOR_SENSOR_GPIO}) {
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_INPUT);
            gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
        }
        auto& mcp = McpServer::GetInstance();
        mcp.AddTool(
            "self.robot.start",
            "Start autonomous roaming with obstacle and edge detection. Only use when asked to "
            "move.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                if (!task_ready_)
                    return std::string("Movement unavailable: motor task did not start.");
                if (!ROBOT_SENSORS_VERIFIED)
                    return std::string(
                        "Movement disabled: calibrate sensors and wheel direction first.");
                if (!ROBOT_IR_DIRECT_CONTROL &&
                    gpio_get_level(ROBOT_FLOOR_SENSOR_GPIO) != ROBOT_FLOOR_DETECTED_LEVEL)
                    return std::string("Cannot start: floor sensor does not see the floor.");
                edge_ = false;
                roaming_ = true;
                return std::string("Roaming started.");
            });
        mcp.AddTool("self.robot.stop", "Stop robot movement immediately.", PropertyList(),
                    [this](const PropertyList&) -> ReturnValue {
                        roaming_ = false;
                        return std::string("Stopping.");
                    });
        mcp.AddTool(
            "self.robot.status", "Report robot movement and raw sensor state for calibration.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                return std::string("roaming=") + (roaming_ ? "yes" : "no") +
                       ", edge_latched=" + (edge_ ? "yes" : "no") +
                       ", front_gpio=" + std::to_string(gpio_get_level(ROBOT_FRONT_SENSOR_GPIO)) +
                       ", floor_gpio=" + std::to_string(gpio_get_level(ROBOT_FLOOR_SENSOR_GPIO));
            });
        task_ready_ = xTaskCreate(Task, "robot_drive", 3072, this, 5, nullptr) == pdPASS;
        if (!task_ready_) {
            roaming_ = false;
            Motors(0, 0);
        } else if (ROBOT_AUTO_START && ROBOT_SENSORS_VERIFIED) {
            roaming_ = true;
            ESP_LOGI("Robot", "Auto-start enabled (roaming=1)");
        }
    }
};
