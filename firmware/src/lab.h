#pragma once
#include "drivers/mfrc522.h"
#include "wire.h"
int lab_dispatch(reply *,const uint8_t *);
int lab_tick(mfrc522 *,reply *,uint32_t);
void lab_finish(mfrc522 *,reply *,unsigned);
