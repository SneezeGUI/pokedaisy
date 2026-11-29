/* Action Replay contract through the public core API; original diagnostic carts only. */
#include "libretro.h"
#include <assert.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* directory;
static const char* analog="off";
static uint8_t* ram;
static size_t state_size;
static void* state;
static void* so;

static bool env(unsigned cmd,void* p){
 switch(cmd){
 case RETRO_ENVIRONMENT_SET_VARIABLES:return true;
 case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:return *(unsigned*)p==RETRO_PIXEL_FORMAT_XRGB8888;
 case RETRO_ENVIRONMENT_SET_GEOMETRY:return true;
 case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
 case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:*(const char**)p=directory;return true;
 case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:*(bool*)p=false;return true;
 case RETRO_ENVIRONMENT_GET_VARIABLE:{
  struct retro_variable* v=p;
  if(!strcmp(v->key,"dsperate_analog")){v->value=analog;return true;}
  if(!strcmp(v->key,"dsperate_frameskip")){v->value="disabled";return true;}
  return false;
 }
 default:return false;
 }
}
static void video(const void* p,unsigned w,unsigned h,size_t pitch){(void)p;(void)w;(void)h;(void)pitch;}
static size_t audio(const int16_t* p,size_t n){(void)p;return n;}
static void poll(void){}
static int16_t input(unsigned p,unsigned d,unsigned i,unsigned id){(void)p;(void)d;(void)i;(void)id;return 0;}

#define DECLARE(n) static __typeof__(&n) n##_fn
DECLARE(retro_set_environment);
DECLARE(retro_set_video_refresh);
DECLARE(retro_set_audio_sample_batch);
DECLARE(retro_set_input_poll);
DECLARE(retro_set_input_state);
DECLARE(retro_init);
DECLARE(retro_load_game);
DECLARE(retro_unload_game);
DECLARE(retro_deinit);
DECLARE(retro_run);
DECLARE(retro_get_memory_data);
DECLARE(retro_get_memory_size);
DECLARE(retro_serialize_size);
DECLARE(retro_serialize);
DECLARE(retro_unserialize);
DECLARE(retro_cheat_reset);
DECLARE(retro_cheat_set);
#define LOAD(n) n##_fn=dlsym(so,#n);assert(n##_fn)
static void load_symbols(void){
 LOAD(retro_set_environment);LOAD(retro_set_video_refresh);LOAD(retro_set_audio_sample_batch);
 LOAD(retro_set_input_poll);LOAD(retro_set_input_state);LOAD(retro_init);LOAD(retro_load_game);
 LOAD(retro_unload_game);LOAD(retro_deinit);LOAD(retro_run);LOAD(retro_get_memory_data);
 LOAD(retro_get_memory_size);LOAD(retro_serialize_size);LOAD(retro_serialize);LOAD(retro_unserialize);
 LOAD(retro_cheat_reset);LOAD(retro_cheat_set);
}

static uint32_t get32(uint32_t offset){
 return (uint32_t)ram[offset]|(uint32_t)ram[offset+1]<<8|(uint32_t)ram[offset+2]<<16|(uint32_t)ram[offset+3]<<24;
}
static void put32(uint32_t offset,uint32_t value){
 for(unsigned i=0;i<4;++i)ram[offset+i]=(uint8_t)(value>>(8*i));
}
static void frames(unsigned n){while(n--)retro_run_fn();}
static void load(const char* path){
 struct retro_game_info game={.path=path};
 assert(retro_load_game_fn(&game));
 ram=retro_get_memory_data_fn(RETRO_MEMORY_SYSTEM_RAM);
 assert(ram&&retro_get_memory_size_fn(RETRO_MEMORY_SYSTEM_RAM)==4*1024*1024);
}
static void save_state(void){
 size_t need=retro_serialize_size_fn();assert(need);
 if(need>state_size){free(state);state=malloc(need);assert(state);state_size=need;}
 assert(retro_serialize_fn(state,need));
}
static void clear_words(void){
 for(uint32_t at=0x300000;at<0x300040;at+=4)put32(at,0);
}

static void ordinary_codes(const char* path){
 load(path);
 clear_words();
 /* Sparse index, multi-pair input, lowercase hex, and both libretro separators. */
 retro_cheat_set_fn(2,true,"02300000 11111111+02300004 22222222");
 frames(2);assert(get32(0x300000)==0x11111111&&get32(0x300004)==0x22222222);
 retro_cheat_set_fn(2,true,"02300000 aaaaaaaa\r\n02300004+bbbbbbbb");
 clear_words();frames(2);assert(get32(0x300000)==0xaaaaaaaa&&get32(0x300004)==0xbbbbbbbb);
 retro_cheat_set_fn(7,true,"02300008 33333333");
 clear_words();frames(2);assert(get32(0x300000)==0xaaaaaaaa&&get32(0x300004)==0xbbbbbbbb&&get32(0x300008)==0x33333333);

 /* A bad later pair rejects the whole new code, including its first write. */
 retro_cheat_set_fn(4,true,"02300010 44444444\n02300014 1234");
 clear_words();frames(2);assert(get32(0x300010)==0&&get32(0x300014)==0);
 const char* bad[]={
  "02300000 deadbeef\n02300004",       /* odd word count */
  "02300000DEADBEEF",                  /* not two eight-digit words */
  "02300000 1234",                     /* short operand */
  "02300000 1111111G",                 /* non-hex */
  "",NULL
 };
 for(unsigned i=0;i<sizeof bad/sizeof *bad;++i){
  retro_cheat_set_fn(2,i&1,bad[i]);    /* malformed disable is atomic too */
  clear_words();frames(2);
  assert(get32(0x300000)==0xaaaaaaaa&&get32(0x300004)==0xbbbbbbbb&&get32(0x300008)==0x33333333);
 }

 /* Disabling replaces the retained text but installs neither old nor new writes. */
 retro_cheat_set_fn(2,false,"02300000 ffffffff+02300004 eeeeeeee");
 clear_words();frames(2);assert(!get32(0x300000)&&!get32(0x300004)&&get32(0x300008)==0x33333333);
 retro_cheat_set_fn(2,true,"02300000 55555555+02300004 66666666");
 frames(2);assert(get32(0x300000)==0x55555555&&get32(0x300004)==0x66666666);
 retro_cheat_reset_fn();clear_words();frames(2);
 assert(!get32(0x300000)&&!get32(0x300004)&&!get32(0x300008));

 /* States restore guest RAM, never an older frontend cheat list. */
 retro_cheat_set_fn(3,true,"02300020 11112222");
 frames(2);assert(get32(0x300020)==0x11112222);save_state();
 retro_cheat_set_fn(3,true,"02300020 33334444");
 retro_cheat_set_fn(6,true,"02300024 55556666");
 frames(2);assert(get32(0x300020)==0x33334444&&get32(0x300024)==0x55556666);
 assert(retro_unserialize_fn(state,state_size));assert(get32(0x300020)==0x11112222);
 frames(2);assert(get32(0x300020)==0x33334444&&get32(0x300024)==0x55556666);
 save_state();retro_cheat_set_fn(3,false,"02300020 33334444");
 assert(retro_unserialize_fn(state,state_size));put32(0x300020,0);frames(2);
 assert(!get32(0x300020)&&get32(0x300024)==0x55556666);

 /* The retained current list also survives a console replacement. */
 retro_cheat_reset_fn();retro_cheat_set_fn(8,true,"02300028 77778888");
 retro_unload_game_fn();load(path);clear_words();frames(2);assert(get32(0x300028)==0x77778888);
 retro_cheat_reset_fn();clear_words();frames(2);assert(!get32(0x300028));
 retro_unload_game_fn();
 puts("PASS action-replay ordinary enable replace disable reset sparse malformed state reload");
}

static void analog_codes(const char* path){
 analog="CPAD";load(path);
 /* SM64DS's built-in CPAD code, against its original instruction and an empty hook body. */
 put32(0x2b324,0xe7d01108);put32(0x4b00,0);frames(4);
 assert(get32(0x2b324)==0xeaff65fb&&get32(0x4b00)==0xe92d400f&&get32(0x4b00+0x1bc)==0x027ffdf0);
 retro_cheat_set_fn(4,true,"02300000 11111111");frames(2);
 assert(get32(0x300000)==0x11111111&&get32(0x2b324)==0xeaff65fb);
 retro_cheat_set_fn(4,true,"02300000 22222222");frames(2);
 assert(get32(0x300000)==0x22222222&&get32(0x2b324)==0xeaff65fb);
 retro_cheat_set_fn(4,false,"02300000 22222222");frames(2);assert(get32(0x2b324)==0xeaff65fb);
 retro_cheat_set_fn(9,true,"02300000 33333333");frames(2);
 assert(get32(0x300000)==0x33333333&&get32(0x2b324)==0xeaff65fb);
 retro_cheat_reset_fn();retro_cheat_set_fn(6,true,"02300000 44444444");frames(2);
 assert(get32(0x300000)==0x44444444&&get32(0x2b324)==0xeaff65fb);
 save_state();

 /* Replace the user code, then load the analog-on state into an analog-off console.
    Its journal must survive every operation above and uninstall the whole hook. */
 retro_cheat_set_fn(6,true,"02300000 55555555");
 retro_unload_game_fn();analog="off";load(path);
 assert(retro_unserialize_fn(state,state_size));frames(3);
 assert(get32(0x2b324)==0xe7d01108&&get32(0x4b00)==0&&get32(0x4b00+0x1bc)==0);
 assert(get32(0x300000)==0x55555555);
 retro_cheat_reset_fn();retro_unload_game_fn();
 puts("PASS action-replay analog coexistence journal state");
}

int main(int argc,char** argv){
 assert(argc==4||argc==5);directory=argv[3];
 so=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);if(!so){puts(dlerror());return 1;}
 load_symbols();
 retro_set_environment_fn(env);retro_set_video_refresh_fn(video);retro_set_audio_sample_batch_fn(audio);
 retro_set_input_poll_fn(poll);retro_set_input_state_fn(input);retro_init_fn();
 if(argc==5){assert(!strcmp(argv[4],"analog"));analog_codes(argv[2]);}
 else ordinary_codes(argv[2]);
 free(state);retro_deinit_fn();dlclose(so);return 0;
}
