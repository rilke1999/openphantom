// SPDX-License-Identifier: MIT
// ============================================================================
//  Sound.h: short tones from the buzzer
// ----------------------------------------------------------------------------
//  play() returns at once; a timer goes from tone to tone. A new sound replaces the one that
//  is playing. In between the pin is low, so that no current flows through the buzzer.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <esp_timer.h>
#include "Settings.h"
#include "config.h"

class Sound {
public:
    enum Kind : uint8_t { WrongMove, TimeUp, Check, Mate, Blunder };

    void begin(Settings& s) {
        settings_ = &s;
        esp_timer_create_args_t a = {};
        a.callback = [](void* p) { static_cast<Sound*>(p)->next(); };
        a.arg = this; a.name = "sound";
        if (esp_timer_create(&a, &timer_) != ESP_OK) timer_ = nullptr;     // then the board stays quiet
    }
    void play(Kind k) {
        if (!timer_ || !settings_->get(Set::Volume)) return;
        esp_timer_stop(timer_);
        tone_ = tones(k);
        esp_timer_start_once(timer_, 1);
    }

private:
    struct Tone { uint16_t hz, ms; };                  // hz 0 = silence, ms 0 = the end
    static constexpr uint8_t CHANNEL = 0;              // the magnets are switched, not dimmed: all are free
    static const Tone* tones(Kind k) {
        static const Tone SOUNDS[5][8] = {
            { { 440, 120 }, { 0, 50 }, { 330, 220 }, {} },                                                  // down: no
            { { 1760, 180 }, { 0, 90 }, { 1760, 180 }, { 0, 90 }, { 1760, 500 }, {} },
            { { 1320, 90 }, {} },
            { { 1047, 130 }, { 784, 130 }, { 523, 320 }, {} },
            { { 587, 100 }, { 0, 60 }, { 587, 100 }, { 0, 60 }, { 392, 260 }, {} },                         // are you sure?
        };
        return SOUNDS[k];
    }
    Settings* settings_ = nullptr;
    esp_timer_handle_t timer_ = nullptr;
    const Tone* volatile tone_ = nullptr;

    void next() {                                      // in the timer's task
        const Tone t = *tone_;
        if (!t.ms || !t.hz) {
            ledcDetachPin(BUZZER_PIN); pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW);
            if (!t.ms) return;
        } else {
            ledcSetup(CHANNEL, t.hz, 10);
            ledcAttachPin(BUZZER_PIN, CHANNEL);
            static const uint16_t DUTY[4] = { 0, 20, 100, 512 };       // of 1024; half is loudest
            ledcWrite(CHANNEL, DUTY[settings_->get(Set::Volume)]);
        }
        tone_ = tone_ + 1;
        esp_timer_start_once(timer_, t.ms * 1000);
    }
};
