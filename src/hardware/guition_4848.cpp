#include "guition_4848.h"

Guition4848::Guition4848() {
    // RGB bus
    {
        auto cfg = _bus.config();
        cfg.panel = &_panel;
        cfg.pin_d0  = GPIO_NUM_4;
        cfg.pin_d1  = GPIO_NUM_5;
        cfg.pin_d2  = GPIO_NUM_6;
        cfg.pin_d3  = GPIO_NUM_7;
        cfg.pin_d4  = GPIO_NUM_15;
        cfg.pin_d5  = GPIO_NUM_8;
        cfg.pin_d6  = GPIO_NUM_20;
        cfg.pin_d7  = GPIO_NUM_3;
        cfg.pin_d8  = GPIO_NUM_46;
        cfg.pin_d9  = GPIO_NUM_9;
        cfg.pin_d10 = GPIO_NUM_10;
        cfg.pin_d11 = GPIO_NUM_11;
        cfg.pin_d12 = GPIO_NUM_12;
        cfg.pin_d13 = GPIO_NUM_13;
        cfg.pin_d14 = GPIO_NUM_14;
        cfg.pin_d15 = GPIO_NUM_0;
        cfg.pin_henable = GPIO_NUM_18;
        cfg.pin_vsync = GPIO_NUM_17;
        cfg.pin_hsync = GPIO_NUM_16;
        cfg.pin_pclk = GPIO_NUM_21;
        cfg.freq_write = 12000000;
        cfg.hsync_polarity = 1;
        cfg.vsync_polarity = 1;
        cfg.hsync_front_porch = 10;
        cfg.hsync_pulse_width = 8;
        cfg.hsync_back_porch = 50;
        cfg.vsync_front_porch = 10;
        cfg.vsync_pulse_width = 8;
        cfg.vsync_back_porch = 20;
        cfg.pclk_active_neg = 1;
        cfg.de_idle_high = 1;
        cfg.pclk_idle_high = 0;
        _bus.config(cfg);
    }

    // ST7701S panel geometry + 3-wire SPI init pins
    {
        auto cfg = _panel.config();
        cfg.memory_width = 480;
        cfg.memory_height = 480;
        cfg.panel_width = 480;
        cfg.panel_height = 480;
        cfg.offset_x = 0;
        cfg.offset_y = 0;
        cfg.offset_rotation = 0;
        cfg.readable = false;
        cfg.invert = false;
        cfg.rgb_order = false;
        cfg.dlen_16bit = false;
        cfg.bus_shared = true;
        _panel.config(cfg);
    }
    {
        auto cfg = _panel.config_detail();
        cfg.pin_cs = GPIO_NUM_39;
        cfg.pin_sclk = GPIO_NUM_48;
        cfg.pin_mosi = GPIO_NUM_47;
        cfg.use_psram = 2;
        _panel.config_detail(cfg);
    }

    // Backlight
    {
        auto cfg = _light.config();
        cfg.pin_bl = GPIO_NUM_38;
        cfg.invert = false;
        cfg.freq = 44100;
        cfg.pwm_channel = 7;
        _light.config(cfg);
        _panel.setLight(&_light);
    }

    // GT911
    {
        auto cfg = _touch.config();
        cfg.x_min = 0;
        cfg.x_max = 480;
        cfg.y_min = 0;
        cfg.y_max = 480;
        cfg.pin_int = GPIO_NUM_NC;
        cfg.pin_rst = GPIO_NUM_NC;
        cfg.bus_shared = false;
        cfg.offset_rotation = 0;
        cfg.i2c_port = I2C_NUM_1;
        cfg.pin_sda = GPIO_NUM_19;
        cfg.pin_scl = GPIO_NUM_45;
        cfg.freq = 400000;
        cfg.i2c_addr = 0x5D;
        _touch.config(cfg);
        _panel.setTouch(&_touch);
    }

    _panel.setBus(&_bus);
    setPanel(&_panel);
}

Guition4848 display;
