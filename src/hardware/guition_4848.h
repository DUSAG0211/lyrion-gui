#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#include <lgfx/v1/platforms/esp32/Light_PWM.hpp>
#include <lgfx/v1/touch/Touch_GT911.hpp>

class Guition4848 : public lgfx::LGFX_Device {
public:
    lgfx::Bus_RGB _bus;
    lgfx::Panel_ST7701_guition_esp32_4848S040 _panel;
    lgfx::Light_PWM _light;
    lgfx::Touch_GT911 _touch;
    Guition4848();
};

extern Guition4848 display;
