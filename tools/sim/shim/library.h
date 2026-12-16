#include "ngpc.h"
#ifndef SHIM_LIB_ONCE
#define SHIM_LIB_ONCE
#define SCR_1_PLANE 1
#define SCR_2_PLANE 2
#define SPRITE_PLANE 3
u8 sim_tick(void);
#define VBCounter (sim_tick())
void InitNGPC(void); void SysSetSystemFont(void); void ClearScreen(u8);
void InstallTileSetAt(const unsigned short T[][8], u16 L, u16 O);
void SetColors(u8,u8,u16,u16,u16); void SetBackgroundColour(u16);
void WaitVsync(void); void PutTile(u8,u8,u8,u8,u16);
void PrintString(u8,u8,u8,u8,const char*);
void SetSprite(u8,u16,u8,u8,u8,u8); void UnsetSprite(u8);
s32 Multiply32bit(s32 a, s32 b);
#ifndef SOUNDEFFECT_DEFINED
#define SOUNDEFFECT_DEFINED
typedef struct tagSoundEffect { u8 Channel; u8 Length; u8 Repeat; u16 InitialTone; u16 ToneStep; u8 ToneSpeed; u8 ToneOWB; u16 ToneLowerLimit; u16 ToneUpperLimit; u8 InitialVol; u8 VolStep; u8 VolSpeed; u8 VolOWB; u8 VolLowerLimit; u8 VolUpperLimit; } SOUNDEFFECT;
#endif
void InstallSoundDriver(void); void InstallSounds(const SOUNDEFFECT S[], u8 N); void PlaySound(u8 n);
#endif
