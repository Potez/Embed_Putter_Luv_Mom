// local_node.h — USE_REMOTE_NODE 0: read door/PIR/flame/sound on the gateway board itself and
// present them exactly like a fresh NodePacket, so sampler/predictor/cloud code stays unchanged.
// The door beams are handled by door_counter (fast polling + people count).
#pragma once
#include "espnow_rx.h"

void local_node_init();
void local_node_fill(RxSnapshot* o);   // called from espnow_take_sample() every 500 ms

// module status
uint32_t local_pir_high_for_ms();      // PIR HIGH continuously for this long (0 = LOW now)
uint32_t local_last_motion_ms();       // millis() of the last PIR HIGH (0 = never)
uint32_t local_flame_low_for_ms();     // flame DO LOW (fire) continuously for this long, raw (even if USE_FLAME=0)
uint16_t local_last_sound_raw();       // peak-to-peak swing over the last ~50 ms (loudness)
uint16_t local_last_sound_dc();        // average AO level (pot setting): ~1500-2500 is best
