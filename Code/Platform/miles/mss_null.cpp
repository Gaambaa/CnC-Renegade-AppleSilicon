/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Silent Miles backend for bring-up: reports that no audio device exists, so WWAudio runs
** with sound disabled (exactly like a PC without a sound card). Replaced by the miniaudio
** backend later; the API surface is in mss.h.
*/
#include "mss.h"

#include <cstring>

namespace {
AIL_file_open_callback g_open = nullptr;
AIL_file_close_callback g_close = nullptr;
AIL_file_seek_callback g_seek = nullptr;
AIL_file_read_callback g_read = nullptr;
char g_last_error[] = "No audio backend (silent bring-up build)";

S32 read_le32(const U8 *p) { return (S32)(p[0] | (p[1] << 8) | (p[2] << 16) | ((U32)p[3] << 24)); }
U16 read_le16(const U8 *p) { return (U16)(p[0] | (p[1] << 8)); }
} // namespace

extern "C" {

void AIL_startup(void) {}
void AIL_shutdown(void) {}
S32 AIL_set_preference(U32, S32) { return 0; }
char *AIL_last_error(void) { return g_last_error; }
void AIL_lock(void) {}
void AIL_unlock(void) {}
void AIL_set_file_callbacks(AIL_file_open_callback o, AIL_file_close_callback c, AIL_file_seek_callback s,
                            AIL_file_read_callback r) {
  g_open = o;
  g_close = c;
  g_seek = s;
  g_read = r;
}
void AIL_stop_timer(HTIMER) {}
void AIL_release_timer_handle(HTIMER) {}

// Parses the RIFF/WAVE header for real: WWAudio uses it to learn rate/channels/bits even
// when no device is open.
S32 AIL_WAV_info(void const *data, AILSOUNDINFO *info) {
  if (!data || !info) return 0;
  const U8 *p = static_cast<const U8 *>(data);
  if (std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) return 0;
  U32 riff_size = (U32)read_le32(p + 4);
  const U8 *end = p + 8 + riff_size;
  const U8 *chunk = p + 12;
  std::memset(info, 0, sizeof(*info));
  bool have_fmt = false, have_data = false;
  while (chunk + 8 <= end) {
    U32 size = (U32)read_le32(chunk + 4);
    const U8 *body = chunk + 8;
    if (std::memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
      info->format = read_le16(body);
      info->channels = read_le16(body + 2);
      info->rate = (U32)read_le32(body + 4);
      info->block_size = read_le16(body + 12);
      info->bits = read_le16(body + 14);
      have_fmt = true;
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      info->data_ptr = body;
      info->data_len = size;
      have_data = true;
    }
    chunk = body + size + (size & 1);
  }
  if (!have_fmt || !have_data) return 0;
  info->initial_ptr = info->data_ptr;
  if (info->format == WAVE_FORMAT_PCM && info->bits && info->channels)
    info->samples = info->data_len / (U32)((info->bits / 8) * info->channels);
  return 1;
}

S32 AIL_waveOutOpen(HDIGDRIVER *driver, void *, S32, LPWAVEFORMAT) {
  if (driver) *driver = nullptr;
  return -1; // no device
}
void AIL_waveOutClose(HDIGDRIVER) {}

HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER) { return nullptr; }
void AIL_release_sample_handle(HSAMPLE) {}
void AIL_init_sample(HSAMPLE) {}
S32 AIL_set_named_sample_file(HSAMPLE, C8 const *, void const *, U32, S32) { return 0; }
void AIL_start_sample(HSAMPLE) {}
void AIL_stop_sample(HSAMPLE) {}
void AIL_resume_sample(HSAMPLE) {}
void AIL_end_sample(HSAMPLE) {}
void AIL_set_sample_volume(HSAMPLE, S32) {}
S32 AIL_sample_volume(HSAMPLE) { return 0; }
void AIL_set_sample_pan(HSAMPLE, S32) {}
S32 AIL_sample_pan(HSAMPLE) { return 64; }
void AIL_set_sample_playback_rate(HSAMPLE, S32) {}
S32 AIL_sample_playback_rate(HSAMPLE) { return 22050; }
void AIL_set_sample_loop_count(HSAMPLE, S32) {}
S32 AIL_sample_loop_count(HSAMPLE) { return 1; }
void AIL_sample_ms_position(HSAMPLE, S32 *total, S32 *current) {
  if (total) *total = 0;
  if (current) *current = 0;
}
void AIL_set_sample_ms_position(HSAMPLE, S32) {}
void AIL_set_sample_user_data(HSAMPLE, U32, SINTa) {}
SINTa AIL_sample_user_data(HSAMPLE, U32) { return 0; }
void AIL_set_sample_processor(HSAMPLE, SAMPLESTAGE, HPROVIDER) {}
void AIL_set_filter_sample_preference(HSAMPLE, C8 const *, void const *) {}
S32 AIL_enumerate_filters(HPROENUM *, HPROVIDER *, C8 **) { return 0; }

HSTREAM AIL_open_stream(HDIGDRIVER, char const *, S32) { return nullptr; }
HSTREAM AIL_open_stream_by_sample(HDIGDRIVER, HSAMPLE, char const *, S32) { return nullptr; }
void AIL_close_stream(HSTREAM) {}
void AIL_start_stream(HSTREAM) {}
void AIL_pause_stream(HSTREAM, S32) {}
void AIL_set_stream_volume(HSTREAM, S32) {}
S32 AIL_stream_volume(HSTREAM) { return 0; }
void AIL_set_stream_pan(HSTREAM, S32) {}
S32 AIL_stream_pan(HSTREAM) { return 64; }
void AIL_set_stream_playback_rate(HSTREAM, S32) {}
S32 AIL_stream_playback_rate(HSTREAM) { return 22050; }
void AIL_set_stream_loop_count(HSTREAM, S32) {}
S32 AIL_stream_loop_count(HSTREAM) { return 1; }
void AIL_set_stream_loop_block(HSTREAM, S32, S32) {}
void AIL_stream_ms_position(HSTREAM, S32 *total, S32 *current) {
  if (total) *total = 0;
  if (current) *current = 0;
}
void AIL_set_stream_ms_position(HSTREAM, S32) {}

S32 AIL_enumerate_3D_providers(HPROENUM *, HPROVIDER *, C8 **) { return 0; }
M3DRESULT AIL_open_3D_provider(HPROVIDER) { return -1; }
void AIL_close_3D_provider(HPROVIDER) {}
void AIL_set_3D_speaker_type(HPROVIDER, S32) {}
H3DPOBJECT AIL_3D_open_listener(HPROVIDER) { return nullptr; }

H3DSAMPLE AIL_allocate_3D_sample_handle(HPROVIDER) { return nullptr; }
void AIL_release_3D_sample_handle(H3DSAMPLE) {}
U32 AIL_set_3D_sample_file(H3DSAMPLE, void const *) { return 0; }
void AIL_start_3D_sample(H3DSAMPLE) {}
void AIL_stop_3D_sample(H3DSAMPLE) {}
void AIL_resume_3D_sample(H3DSAMPLE) {}
void AIL_end_3D_sample(H3DSAMPLE) {}
void AIL_set_3D_sample_volume(H3DSAMPLE, S32) {}
S32 AIL_3D_sample_volume(H3DSAMPLE) { return 0; }
void AIL_set_3D_sample_playback_rate(H3DSAMPLE, S32) {}
S32 AIL_3D_sample_playback_rate(H3DSAMPLE) { return 22050; }
void AIL_set_3D_sample_loop_count(H3DSAMPLE, U32) {}
U32 AIL_3D_sample_loop_count(H3DSAMPLE) { return 1; }
void AIL_set_3D_sample_offset(H3DSAMPLE, U32) {}
U32 AIL_3D_sample_offset(H3DSAMPLE) { return 0; }
U32 AIL_3D_sample_length(H3DSAMPLE) { return 0; }
void AIL_set_3D_sample_distances(H3DSAMPLE, F32, F32) {}
void AIL_set_3D_sample_effects_level(H3DSAMPLE, F32) {}

void AIL_set_3D_position(H3DPOBJECT, F32, F32, F32) {}
void AIL_set_3D_orientation(H3DPOBJECT, F32, F32, F32, F32, F32, F32) {}
void AIL_set_3D_velocity_vector(H3DPOBJECT, F32, F32, F32) {}
void AIL_set_3D_object_user_data(H3DPOBJECT, U32, SINTa) {}
SINTa AIL_3D_object_user_data(H3DPOBJECT, U32) { return 0; }

} // extern "C"
