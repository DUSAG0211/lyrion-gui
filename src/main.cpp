#include <Arduino.h>
#include <WiFi.h>
#include <lvgl.h>
#include <esp_heap_caps.h>
#include "hardware/guition_4848.h"
#include "lyrion/lyrion_client.h"
#include "ui.h"
#include "secrets.h"

static lv_color_t*buf;static LyrionClient client;static uint32_t lastFallback=0,lastTouch=0;static uint8_t bright=100;static bool lastWifi=false;
static void applyBrightness(uint8_t level){if(level!=bright){bright=level;display.setBrightness(level);Serial.printf("[BL] brightness=%u\n",(unsigned)level);}}
static constexpr size_t LV_PARTIAL_BUF_PIXELS=480*40;
static constexpr size_t LV_FULL_BUF_PIXELS=480*480;
static uint32_t tick(){return millis();}
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*p){int w=a->x2-a->x1+1,h=a->y2-a->y1+1;display.startWrite();display.setAddrWindow(a->x1,a->y1,w,h);display.writePixels((lgfx::rgb565_t*)p,w*h);display.endWrite();display.waitDMA();lv_display_flush_ready(d);}
static void touch(lv_indev_t*,lv_indev_data_t*d){uint16_t x,y;if(display.getTouch(&x,&y)){lastTouch=millis();d->point.x=x;d->point.y=y;d->state=LV_INDEV_STATE_PRESSED;}else d->state=LV_INDEV_STATE_RELEASED;}
static void wifi(){WiFi.mode(WIFI_STA);WiFi.setSleep(false);WiFi.begin(WIFI_SSID,WIFI_PASSWORD);uint32_t t=millis();while(WiFi.status()!=WL_CONNECTED&&millis()-t<15000)delay(200);}
void setup(){Serial.begin(115200);delay(300);Serial.println("Lyrion Touch 0.5.51");bool displayOk=display.init();display.setRotation(0);Serial.printf("Display init: %s\n",displayOk?"OK":"FAIL");Serial.printf("PSRAM: %s (%u bytes)\n",psramFound()?"OK":"nicht gefunden",(unsigned)ESP.getPsramSize());bright=255;applyBrightness(100);lv_init();lv_tick_set_cb(tick);
    bool fullRender=true;
    buf=(lv_color_t*)heap_caps_malloc(sizeof(lv_color_t)*LV_FULL_BUF_PIXELS,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!buf){fullRender=false;buf=(lv_color_t*)heap_caps_malloc(sizeof(lv_color_t)*LV_PARTIAL_BUF_PIXELS,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);}
    if(!buf)buf=(lv_color_t*)heap_caps_malloc(sizeof(lv_color_t)*LV_PARTIAL_BUF_PIXELS,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!buf){Serial.println("LVGL Buffer konnte nicht angelegt werden");while(1)delay(1000);}lv_display_t*d=lv_display_create(480,480);lv_display_set_buffers(d,buf,nullptr,sizeof(lv_color_t)*(fullRender?LV_FULL_BUF_PIXELS:LV_PARTIAL_BUF_PIXELS),fullRender?LV_DISPLAY_RENDER_MODE_FULL:LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);lv_indev_t*i=lv_indev_create();lv_indev_set_type(i,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(i,touch);wifi();client.begin(LYRIC_SERVER_HOST,LYRIC_SERVER_PORT);ui_init(&client);std::vector<LyrionPlayer>p;if(client.getPlayers(p)){ui_set_players(p);ui_set_connection(true);}else ui_set_connection(false);lastTouch=millis();}
void loop(){
    lv_timer_handler();
    LyrionStatus s;
    if(client.pollSubscription(s)) ui_set_status(s);
    ui_tick();
    if(millis()-lastFallback>15000){
        lastFallback=millis();
        if(WiFi.status()!=WL_CONNECTED){
            ui_set_connection(false);
        }else if(!client.subscriptionConnected()){
            if(client.reconnectSubscription()){
                ui_set_connection(true);
            }else {
                ui_set_connection(false);
            }
        }
    }
    uint32_t idle=millis()-lastTouch;
    if(idle>=300000) applyBrightness(0);
    else if(idle>=60000) applyBrightness(25);
    else applyBrightness(100);
    delay(2);
}
