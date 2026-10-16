#pragma once
#include <lvgl.h>
#include "lyrion/lyrion_client.h"
void ui_init(LyrionClient*);
void ui_set_players(const std::vector<LyrionPlayer>&);
void ui_set_status(const LyrionStatus&);
void ui_set_connection(bool);
void ui_tick();
