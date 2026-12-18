/* Small XAudio2-style mixer: source voices with queued buffers, mixed to 48 kHz stereo. */
#include <stdint.h>
#define AU_RATE 48000
typedef struct {uint32_t flags,bytes; const uint8_t*data; uint32_t play_begin,play_length,loop_begin,loop_length,loop_count,context;} AuBuffer;
void au_open(void);                 /* starts the sound device (Android) or the dump file (test build) */
void au_pause(int paused);          /* app in the background */
void au_frame(void);                /* test build: consume 1/60 s of sound per video frame */
int  au_voice_new(int tag,int channels,int rate,int block_align,int bits,uint32_t callback_object);
void au_voice_free(int v);
void au_submit(int v,const AuBuffer*b);
void au_start(int v); void au_stop(int v); void au_flush(int v); void au_exit_loop(int v);
void au_volume(int v,float vol); void au_master_volume(float vol);
void au_ratio(int v,float ratio); void au_rate(int v,int rate);
void au_matrix(int v,int src,int dst,const float*m);
unsigned au_queued(int v); uint64_t au_played(int v);
/* buffer-end callbacks the game is waiting for */
int  au_pending(void);
int  au_take(uint32_t*callback_object,uint32_t*context);
