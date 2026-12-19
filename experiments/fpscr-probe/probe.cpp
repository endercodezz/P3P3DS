// Scalar FPU results of the New 3DS with libctru's FPSCR (flush-to-zero, default
// NaN) and with both modes off, for comparison with the PSP (pspautotests
// cpu/fpu/roundmode.expected, #258). Output: top screen and sdmc:/fpu_probe.txt.
// The second table may crash on hardware: without those modes the VFP11 hands
// subnormals and NaN operands to support code, and it is not known whether the
// 3DS kernel has any. Each line is therefore flushed to the file as it is made.
//
// Build (devkitARM, from this folder; outputs go to the workspace's .tmp):
//   arm-none-eabi-g++ -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -D__3DS__
//     -I$DEVKITPRO/libctru/include probe.cpp -specs=3dsx.specs -L$DEVKITPRO/libctru/lib -lctru -lm -o ../../.tmp/fpscr.elf
//   3dsxtool ../../.tmp/fpscr.elf ../../.tmp/fpscr.3dsx
#include <3ds.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <unistd.h>
static uint32_t getfp(){uint32_t v;asm volatile("vmrs %0, fpscr":"=r"(v));return v;}
static void setfp(uint32_t v){asm volatile("vmsr fpscr, %0"::"r"(v));}
#define OP2(n,i) static uint32_t n(uint32_t a,uint32_t b){uint32_t r;asm volatile("vmov s0,%1\n vmov s1,%2\n " i " s2,s0,s1\n vmov %0,s2":"=r"(r):"r"(a),"r"(b):"s0","s1","s2");return r;}
OP2(add_,"vadd.f32") OP2(sub_,"vsub.f32") OP2(mul_,"vmul.f32") OP2(div_,"vdiv.f32")
static uint32_t sqrt_(uint32_t a){uint32_t r;asm volatile("vmov s0,%1\n vsqrt.f32 s2,s0\n vmov %0,s2":"=r"(r):"r"(a):"s0","s2");return r;}
static const uint32_t T[][2]={{0x00800000,0x3f000000},{0x00400000,0x3f800000},{0x00800000,0x00800001},{0xffc00000,0x3f800000},{0x7f800001,0x3f800000},{0x3f800000,0xffc00000},{0x7fc00000,0xffc00000},{0xbf800000,0x40400000},{0x00000000,0x00000000}};
int main(){
  gfxInitDefault(); consoleInit(GFX_TOP,nullptr);
  FILE*f=fopen("sdmc:/fpu_probe.txt","w");
  auto say=[&](const char*s){printf("%s",s); if(f){fputs(s,f);fflush(f);fsync(fileno(f));}};
  char b[200]; const uint32_t saved=getfp();
  const uint32_t modes[2]={saved,saved&~0x03000000u};
  for(uint32_t m:modes){
    snprintf(b,sizeof b,"== fpscr %08lx ==\n",(unsigned long)m); say(b);
    for(auto&t:T){
      setfp(m); uint32_t r[5]={add_(t[0],t[1]),sub_(t[0],t[1]),mul_(t[0],t[1]),div_(t[0],t[1]),sqrt_(t[0])}; setfp(saved);
      snprintf(b,sizeof b,"%08lx %08lx: add %08lx sub %08lx mul %08lx div %08lx sqrt(a) %08lx\n",(unsigned long)t[0],(unsigned long)t[1],(unsigned long)r[0],(unsigned long)r[1],(unsigned long)r[2],(unsigned long)r[3],(unsigned long)r[4]); say(b);
    }
  }
  say("done\n"); if(f)fclose(f);
  while(aptMainLoop()){hidScanInput(); if(hidKeysDown()&KEY_START)break; gspWaitForVBlank();}
  gfxExit();
}
