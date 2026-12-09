/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Replacement for the Miles Sound System 6 header (RAD's proprietary SDK). It declares the
** subset of the Miles API that WWAudio uses, so the engine's audio code stays unchanged.
** The implementation lives in Platform/miles (a silent "null" backend for bring-up, later
** miniaudio).
**
** Differences from Miles 6, all needed for 64-bit:
**  - sample user data is pointer sized (SINTa), the engine stores object pointers in it;
**  - handles are opaque pointers.
*/
#pragma once
#ifndef REBEL_MSS_H
#define REBEL_MSS_H

#include <stdint.h>

#include <mmsystem.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- basic types */
typedef uint8_t U8;
typedef int8_t S8;
typedef uint16_t U16;
typedef int16_t S16;
typedef uint32_t U32;
typedef int32_t S32;
typedef float F32;
typedef double F64;
typedef char C8;
typedef intptr_t SINTa;  /* pointer-sized signed */
typedef uintptr_t UINTa; /* pointer-sized unsigned */

#define AILCALLBACK
#define AILEXPORT

#ifndef YES
#define YES 1
#endif
#ifndef NO
#define NO 0
#endif

/* ---------------------------------------------------------------- handles */
/* The engine reads emulated_ds to decide between DirectSound and waveOut. */
struct _DIG_DRIVER {
  S32 emulated_ds;
};
typedef struct _DIG_DRIVER *HDIGDRIVER;
typedef struct _SAMPLE *HSAMPLE;
typedef struct _STREAM *HSTREAM;
typedef struct h3DPOBJECT *H3DPOBJECT;
typedef H3DPOBJECT H3DSAMPLE;
typedef UINTa HPROVIDER;
typedef UINTa HPROENUM;
typedef S32 HTIMER;
typedef S32 M3DRESULT;

#define HPROENUM_FIRST 0

/* ---------------------------------------------------------------- constants */
#define AIL_NO_ERROR 0
#define M3D_NOERR 0

/* AIL_set_preference() numbers */
#define DIG_USE_WAVEOUT 15
#define AIL_LOCK_PROTECTION 18

/* 3D speaker types */
#define AIL_3D_2_SPEAKER 0
#define AIL_3D_HEADPHONE 1
#define AIL_3D_SURROUND 2
#define AIL_3D_4_SPEAKER 3

/* file callback seek origins */
#define AIL_FILE_SEEK_BEGIN 0
#define AIL_FILE_SEEK_CURRENT 1
#define AIL_FILE_SEEK_END 2

/* EAX environments */
#define ENVIRONMENT_GENERIC 0

/* sample pipeline stages */
typedef enum { SP_ASI_DECODER = 0, SP_FILTER, SP_FILTER_0 = SP_FILTER, SP_MERGE, N_SAMPLE_STAGES } SAMPLESTAGE;
#define DP_FILTER SP_FILTER

/* ---------------------------------------------------------------- structures */
typedef struct _AILSOUNDINFO {
  S32 format;
  void const *data_ptr;
  U32 data_len;
  U32 rate;
  S32 bits;
  S32 channels;
  U32 samples;
  U32 block_size;
  void const *initial_ptr;
} AILSOUNDINFO;

/* ---------------------------------------------------------------- file callbacks */
/* File handles are pointer sized (Miles 6 used U32): the engine stores FileClass pointers. */
typedef UINTa MILES_FILE_HANDLE;
typedef U32(AILCALLBACK *AIL_file_open_callback)(char const *filename, MILES_FILE_HANDLE *file_handle);
typedef void(AILCALLBACK *AIL_file_close_callback)(MILES_FILE_HANDLE file_handle);
typedef S32(AILCALLBACK *AIL_file_seek_callback)(MILES_FILE_HANDLE file_handle, S32 offset, U32 type);
typedef U32(AILCALLBACK *AIL_file_read_callback)(MILES_FILE_HANDLE file_handle, void *buffer, U32 bytes);

/* ---------------------------------------------------------------- system */
void AIL_startup(void);
void AIL_shutdown(void);
S32 AIL_set_preference(U32 number, S32 value);
char *AIL_last_error(void);
void AIL_lock(void);
void AIL_unlock(void);
void AIL_set_file_callbacks(AIL_file_open_callback opencb, AIL_file_close_callback closecb,
                            AIL_file_seek_callback seekcb, AIL_file_read_callback readcb);
void AIL_stop_timer(HTIMER timer);
void AIL_release_timer_handle(HTIMER timer);
S32 AIL_WAV_info(void const *data, AILSOUNDINFO *info);

/* ---------------------------------------------------------------- 2D driver and samples */
S32 AIL_waveOutOpen(HDIGDRIVER *driver, void *wave_out, S32 device_id, LPWAVEFORMAT format);
void AIL_waveOutClose(HDIGDRIVER driver);

HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER driver);
void AIL_release_sample_handle(HSAMPLE sample);
void AIL_init_sample(HSAMPLE sample);
S32 AIL_set_named_sample_file(HSAMPLE sample, C8 const *file_type_suffix, void const *file_image, U32 file_size,
                              S32 block);
void AIL_start_sample(HSAMPLE sample);
void AIL_stop_sample(HSAMPLE sample);
void AIL_resume_sample(HSAMPLE sample);
void AIL_end_sample(HSAMPLE sample);
void AIL_set_sample_volume(HSAMPLE sample, S32 volume);
S32 AIL_sample_volume(HSAMPLE sample);
void AIL_set_sample_pan(HSAMPLE sample, S32 pan);
S32 AIL_sample_pan(HSAMPLE sample);
void AIL_set_sample_playback_rate(HSAMPLE sample, S32 rate);
S32 AIL_sample_playback_rate(HSAMPLE sample);
void AIL_set_sample_loop_count(HSAMPLE sample, S32 count);
S32 AIL_sample_loop_count(HSAMPLE sample);
void AIL_sample_ms_position(HSAMPLE sample, S32 *total_ms, S32 *current_ms);
void AIL_set_sample_ms_position(HSAMPLE sample, S32 ms);
void AIL_set_sample_user_data(HSAMPLE sample, U32 index, SINTa value);
SINTa AIL_sample_user_data(HSAMPLE sample, U32 index);
void AIL_set_sample_processor(HSAMPLE sample, SAMPLESTAGE stage, HPROVIDER provider);
void AIL_set_filter_sample_preference(HSAMPLE sample, C8 const *name, void const *value);
S32 AIL_enumerate_filters(HPROENUM *next, HPROVIDER *dest, C8 **name);

/* ---------------------------------------------------------------- streams */
HSTREAM AIL_open_stream(HDIGDRIVER driver, char const *filename, S32 stream_mem);
HSTREAM AIL_open_stream_by_sample(HDIGDRIVER driver, HSAMPLE sample, char const *filename, S32 stream_mem);
void AIL_close_stream(HSTREAM stream);
void AIL_start_stream(HSTREAM stream);
void AIL_pause_stream(HSTREAM stream, S32 onoff);
void AIL_set_stream_volume(HSTREAM stream, S32 volume);
S32 AIL_stream_volume(HSTREAM stream);
void AIL_set_stream_pan(HSTREAM stream, S32 pan);
S32 AIL_stream_pan(HSTREAM stream);
void AIL_set_stream_playback_rate(HSTREAM stream, S32 rate);
S32 AIL_stream_playback_rate(HSTREAM stream);
void AIL_set_stream_loop_count(HSTREAM stream, S32 count);
S32 AIL_stream_loop_count(HSTREAM stream);
void AIL_set_stream_loop_block(HSTREAM stream, S32 loop_start, S32 loop_end);
void AIL_stream_ms_position(HSTREAM stream, S32 *total_ms, S32 *current_ms);
void AIL_set_stream_ms_position(HSTREAM stream, S32 ms);

/* ---------------------------------------------------------------- 3D providers and samples */
S32 AIL_enumerate_3D_providers(HPROENUM *next, HPROVIDER *dest, C8 **name);
M3DRESULT AIL_open_3D_provider(HPROVIDER provider);
void AIL_close_3D_provider(HPROVIDER provider);
void AIL_set_3D_speaker_type(HPROVIDER provider, S32 speaker_type);
H3DPOBJECT AIL_3D_open_listener(HPROVIDER provider);

H3DSAMPLE AIL_allocate_3D_sample_handle(HPROVIDER provider);
void AIL_release_3D_sample_handle(H3DSAMPLE sample);
U32 AIL_set_3D_sample_file(H3DSAMPLE sample, void const *file_image);
void AIL_start_3D_sample(H3DSAMPLE sample);
void AIL_stop_3D_sample(H3DSAMPLE sample);
void AIL_resume_3D_sample(H3DSAMPLE sample);
void AIL_end_3D_sample(H3DSAMPLE sample);
void AIL_set_3D_sample_volume(H3DSAMPLE sample, S32 volume);
S32 AIL_3D_sample_volume(H3DSAMPLE sample);
void AIL_set_3D_sample_playback_rate(H3DSAMPLE sample, S32 rate);
S32 AIL_3D_sample_playback_rate(H3DSAMPLE sample);
void AIL_set_3D_sample_loop_count(H3DSAMPLE sample, U32 count);
U32 AIL_3D_sample_loop_count(H3DSAMPLE sample);
void AIL_set_3D_sample_offset(H3DSAMPLE sample, U32 offset);
U32 AIL_3D_sample_offset(H3DSAMPLE sample);
U32 AIL_3D_sample_length(H3DSAMPLE sample);
void AIL_set_3D_sample_distances(H3DSAMPLE sample, F32 max_dist, F32 min_dist);
void AIL_set_3D_sample_effects_level(H3DSAMPLE sample, F32 effects_level);

void AIL_set_3D_position(H3DPOBJECT obj, F32 x, F32 y, F32 z);
void AIL_set_3D_orientation(H3DPOBJECT obj, F32 x_face, F32 y_face, F32 z_face, F32 x_up, F32 y_up, F32 z_up);
void AIL_set_3D_velocity_vector(H3DPOBJECT obj, F32 dx_per_ms, F32 dy_per_ms, F32 dz_per_ms);
void AIL_set_3D_object_user_data(H3DPOBJECT obj, U32 index, SINTa value);
SINTa AIL_3D_object_user_data(H3DPOBJECT obj, U32 index);

#ifdef __cplusplus
}
#endif

#endif /* REBEL_MSS_H */
