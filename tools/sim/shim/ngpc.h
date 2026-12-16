#ifndef NGPC_H
#define NGPC_H
#include <stdio.h>
#include <stdlib.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef signed char s8; typedef signed short s16; typedef signed int s32;
#define RGB(r,g,b) (((u16)(r)&15) | (((u16)(g)&15)<<4) | (((u16)(b)&15)<<8))
#define __interrupt
#define __asm(x)
typedef void Interrupt(void);
extern u8 R[0x10000];
extern u8 sim_joy; extern u16 sim_bgpal; extern u16 sim_p1[1024], sim_p2[1024]; extern Interrupt *sim_hbl;
#define JOYPAD sim_joy
#define BG_PAL sim_bgpal
#define SCROLL_PLANE_1 sim_p1
#define SCROLL_PLANE_2 sim_p2
#define HBL_INT sim_hbl
#define J_UP 0x01
#define J_DOWN 0x02
#define J_LEFT 0x04
#define J_RIGHT 0x08
#define J_A 0x10
#define J_B 0x20
#define J_OPTION 0x40
#endif
