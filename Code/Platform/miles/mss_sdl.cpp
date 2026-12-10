/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Miles Sound System replacement on top of SDL3 audio. It implements the subset of the Miles 6
** API that WWAudio uses (mss.h):
**
**  - one output device (SDL audio stream, stereo float), mixed here;
**  - 2D samples: volume, pan, playback rate, loop count, position;
**  - streams (music): read through the engine's file callbacks, decoded in the background;
**  - one 3D provider ("Fast 2D Positional"): distance attenuation and panning relative to the
**    listener, which is what Miles' own software provider does;
**  - decoders: WAV PCM (8/16 bit) and IMA ADPCM here; MP3 and anything else through
**    AudioToolbox on Apple platforms.
**
** The engine keeps its own clock for when sounds end (AudibleSoundClass::Update_Play_Position),
** so no end-of-sample callbacks are needed. Every API call and the mixer share one lock, like
** Miles' AIL_lock.
**
** REBEL_AUDIO=0 in the environment disables the device (the game then runs silent).
*/
#include "mss.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#endif

/* ================================================================ decoded audio */
namespace {

constexpr int kOutputRate = 44100;
constexpr size_t kBlockShift = 15; // 32768 frames per block
constexpr size_t kBlockFrames = size_t(1) << kBlockShift;

std::recursive_mutex g_lock; // AIL_lock and the mixer

// Float PCM, interleaved, stored in fixed-size blocks so a background decoder can append while
// the mixer reads (appending never moves existing frames).
struct Pcm {
  int channels = 1;
  int rate = 22050;
  int src_bytes_per_frame = 2;   // in the original file, for byte offsets (3D sample offset)
  U32 src_data_bytes = 0;        // size of the original "data" chunk
  std::vector<std::unique_ptr<float[]>> blocks;
  std::atomic<size_t> frames{0}; // decoded so far
  std::atomic<bool> complete{false};

  // grow_lock: held while the block list grows, when the mixer may be reading it.
  float *Append_Frame_Slot(std::recursive_mutex *grow_lock = nullptr) {
    size_t n = frames.load(std::memory_order_relaxed);
    if ((n >> kBlockShift) >= blocks.size()) {
      std::unique_ptr<float[]> block(new float[kBlockFrames * channels]);
      if (grow_lock) {
        std::lock_guard<std::recursive_mutex> guard(*grow_lock);
        blocks.push_back(std::move(block));
      } else {
        blocks.push_back(std::move(block));
      }
    }
    return &blocks[n >> kBlockShift][(n & (kBlockFrames - 1)) * channels];
  }
  float At(size_t frame, int channel) const {
    return blocks[frame >> kBlockShift][(frame & (kBlockFrames - 1)) * channels + channel];
  }
};

using PcmPtr = std::shared_ptr<Pcm>;
char g_last_error[256] = "";

void Set_Error(const char *fmt, const char *detail = "") { std::snprintf(g_last_error, sizeof(g_last_error), fmt, detail); }

U32 Le32(const U8 *p) { return (U32)p[0] | ((U32)p[1] << 8) | ((U32)p[2] << 16) | ((U32)p[3] << 24); }
U16 Le16(const U8 *p) { return (U16)(p[0] | (p[1] << 8)); }

struct WavInfo {
  U16 format = 0, channels = 0, bits = 0, block_align = 0, samples_per_block = 0;
  U32 rate = 0;
  const U8 *data = nullptr;
  U32 data_len = 0;
};

bool Parse_Wav(const void *image, size_t size, WavInfo &w) {
  const U8 *p = static_cast<const U8 *>(image);
  if (!p || size < 12 || std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) return false;
  size_t riff_end = std::min(size, (size_t)Le32(p + 4) + 8);
  if (size == (size_t)-1) riff_end = (size_t)Le32(p + 4) + 8; // unknown image size: trust the header
  const U8 *chunk = p + 12, *end = p + riff_end;
  bool fmt = false;
  while (chunk + 8 <= end) {
    U32 len = Le32(chunk + 4);
    const U8 *body = chunk + 8;
    if (std::memcmp(chunk, "fmt ", 4) == 0 && len >= 16) {
      w.format = Le16(body);
      w.channels = Le16(body + 2);
      w.rate = Le32(body + 4);
      w.block_align = Le16(body + 12);
      w.bits = Le16(body + 14);
      if (len >= 20) w.samples_per_block = Le16(body + 18);
      fmt = true;
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      w.data = body;
      w.data_len = (U32)std::min<size_t>(len, (size_t)(end - body));
      // Callers that do not know the image size (AIL_WAV_info) may pass only the start of the
      // file (WWAudio reads a 4 KB header for streamed sounds): never walk past the samples.
      if (fmt || size == (size_t)-1) break;
    }
    chunk = body + len + (len & 1);
    if (size == (size_t)-1 && chunk - p > 65536) break; // headers are small
  }
  return fmt && w.data && w.channels > 0 && w.rate > 0;
}

/* ---------------------------------------------------------------- PCM and IMA ADPCM */
bool Decode_Pcm(const WavInfo &w, Pcm &out) {
  if (w.bits != 8 && w.bits != 16) return false;
  int bytes = w.bits / 8;
  size_t frames = w.data_len / (size_t)(bytes * w.channels);
  for (size_t f = 0; f < frames; ++f) {
    float *dst = out.Append_Frame_Slot();
    for (int c = 0; c < w.channels; ++c) {
      const U8 *s = w.data + (f * w.channels + c) * bytes;
      dst[c] = bytes == 1 ? ((int)s[0] - 128) / 128.0f : (int16_t)Le16(s) / 32768.0f;
    }
    out.frames.store(f + 1, std::memory_order_release);
  }
  out.src_bytes_per_frame = bytes * w.channels;
  return true;
}

const int kImaStep[89] = {7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,
                          25,    28,    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,
                          88,    97,    107,   118,   130,   143,   157,   173,   190,   209,   230,   253,   279,
                          307,   337,   371,   408,   449,   494,   544,   598,   658,   724,   796,   876,   963,
                          1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,  3327,
                          3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487,
                          12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
const int kImaIndex[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

struct ImaState {
  int predictor = 0, index = 0;
  int16_t Next(int nibble) {
    int step = kImaStep[index];
    int diff = step >> 3;
    if (nibble & 1) diff += step >> 2;
    if (nibble & 2) diff += step >> 1;
    if (nibble & 4) diff += step;
    predictor += (nibble & 8) ? -diff : diff;
    predictor = std::clamp(predictor, -32768, 32767);
    index = std::clamp(index + kImaIndex[nibble & 15], 0, 88);
    return (int16_t)predictor;
  }
};

bool Decode_Ima_Adpcm(const WavInfo &w, Pcm &out) {
  const int ch = w.channels;
  if (ch < 1 || ch > 2 || w.block_align < 4 * ch) return false;
  int per_block = w.samples_per_block ? w.samples_per_block : (w.block_align - 4 * ch) * 8 / (4 * ch) + 1;
  std::vector<int16_t> block((size_t)per_block * ch);
  for (U32 offset = 0; offset + 4u * ch <= w.data_len; offset += w.block_align) {
    const U8 *b = w.data + offset;
    U32 avail = std::min<U32>(w.block_align, w.data_len - offset);
    ImaState st[2];
    for (int c = 0; c < ch; ++c) {
      st[c].predictor = (int16_t)Le16(b + 4 * c);
      st[c].index = std::clamp((int)b[4 * c + 2], 0, 88);
      block[c] = (int16_t)st[c].predictor;
    }
    int produced = 1;
    const U8 *data = b + 4 * ch;
    U32 data_bytes = avail - 4 * ch;
    // Each channel contributes 4 bytes (8 samples) at a time, interleaved by channel.
    for (U32 group = 0; group + 4u * ch <= data_bytes && produced < per_block; group += 4 * ch) {
      for (int c = 0; c < ch; ++c) {
        const U8 *bytes = data + group + 4 * c;
        for (int i = 0; i < 8 && produced + i < per_block; ++i) {
          int nibble = (i & 1) ? (bytes[i >> 1] >> 4) : (bytes[i >> 1] & 15);
          block[(size_t)(produced + i) * ch + c] = st[c].Next(nibble);
        }
      }
      produced += 8;
    }
    produced = std::min(produced, per_block);
    for (int f = 0; f < produced; ++f) {
      float *dst = out.Append_Frame_Slot();
      for (int c = 0; c < ch; ++c) dst[c] = block[(size_t)f * ch + c] / 32768.0f;
      out.frames.fetch_add(1, std::memory_order_release);
    }
  }
  out.src_bytes_per_frame = 2 * ch; // Miles reports ADPCM offsets in decoded 16-bit units
  return true;
}

/* ---------------------------------------------------------------- AudioToolbox (MP3 etc.) */
#ifdef __APPLE__
struct MemoryFile {
  const U8 *data;
  size_t size;
};

OSStatus Mem_Read(void *client, SInt64 pos, UInt32 count, void *buffer, UInt32 *actual) {
  auto *m = static_cast<MemoryFile *>(client);
  if (pos < 0 || (size_t)pos >= m->size) {
    *actual = 0;
    return noErr;
  }
  *actual = (UInt32)std::min<size_t>(count, m->size - (size_t)pos);
  std::memcpy(buffer, m->data + pos, *actual);
  return noErr;
}
SInt64 Mem_Size(void *client) { return (SInt64) static_cast<MemoryFile *>(client)->size; }

// Opens the image and reports its format; Decode_With_AudioToolbox_Run then fills the Pcm.
struct ToolboxDecoder {
  std::vector<U8> owned; // the file image, when the decoder outlives its stream (see AIL_close_stream)
  MemoryFile mem;
  AudioFileID file = nullptr;
  ExtAudioFileRef ext = nullptr;

  bool Open(const void *image, size_t size, AudioFileTypeID hint, Pcm &out) {
    mem = {static_cast<const U8 *>(image), size};
    if (AudioFileOpenWithCallbacks(&mem, Mem_Read, nullptr, Mem_Size, nullptr, hint, &file) != noErr) return false;
    if (ExtAudioFileWrapAudioFileID(file, false, &ext) != noErr) return false;
    AudioStreamBasicDescription in = {};
    UInt32 size_in = sizeof(in);
    if (ExtAudioFileGetProperty(ext, kExtAudioFileProperty_FileDataFormat, &size_in, &in) != noErr) return false;
    out.channels = std::clamp((int)in.mChannelsPerFrame, 1, 2);
    out.rate = in.mSampleRate > 0 ? (int)in.mSampleRate : 44100;
    out.src_bytes_per_frame = 2 * out.channels;
    AudioStreamBasicDescription client = {};
    client.mSampleRate = out.rate;
    client.mFormatID = kAudioFormatLinearPCM;
    client.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    client.mChannelsPerFrame = (UInt32)out.channels;
    client.mBitsPerChannel = 32;
    client.mBytesPerFrame = client.mBytesPerPacket = 4 * (UInt32)out.channels;
    client.mFramesPerPacket = 1;
    return ExtAudioFileSetProperty(ext, kExtAudioFileProperty_ClientDataFormat, sizeof(client), &client) == noErr;
  }

  // Decodes everything (or until cancel). The frames become visible to the mixer as they are
  // produced; grow_lock is taken while the block list grows (see Pcm::Append_Frame_Slot).
  void Run(Pcm &out, std::recursive_mutex *grow_lock, const std::atomic<bool> *cancel = nullptr) {
    std::vector<float> chunk(4096 * (size_t)out.channels);
    while (!(cancel && cancel->load())) {
      AudioBufferList list;
      list.mNumberBuffers = 1;
      list.mBuffers[0].mNumberChannels = (UInt32)out.channels;
      list.mBuffers[0].mDataByteSize = (UInt32)(chunk.size() * sizeof(float));
      list.mBuffers[0].mData = chunk.data();
      UInt32 frames = 4096;
      if (ExtAudioFileRead(ext, &frames, &list) != noErr || frames == 0) break;
      for (UInt32 f = 0; f < frames; ++f) {
        float *dst = out.Append_Frame_Slot(grow_lock);
        std::memcpy(dst, &chunk[(size_t)f * out.channels], sizeof(float) * out.channels);
        out.frames.fetch_add(1, std::memory_order_release);
      }
    }
    out.src_data_bytes = (U32)(out.frames.load() * out.src_bytes_per_frame);
  }

  ~ToolboxDecoder() {
    if (ext) ExtAudioFileDispose(ext);
    if (file) AudioFileClose(file);
  }
};
#endif

bool Ends_With(const char *name, const char *suffix) {
  if (!name) return false;
  size_t n = std::strlen(name), s = std::strlen(suffix);
  return n >= s && strcasecmp(name + n - s, suffix) == 0;
}

// Decodes a complete in-memory file. size may be (size_t)-1 for WAV images whose size the
// caller does not know (AIL_set_3D_sample_file): the RIFF header gives it.
PcmPtr Decode_Image(const void *image, size_t size, const char *name_hint) {
  auto pcm = std::make_shared<Pcm>();
  WavInfo w;
  if (Parse_Wav(image, size, w)) {
    pcm->channels = w.channels;
    pcm->rate = (int)w.rate;
    pcm->src_data_bytes = w.data_len;
    bool ok = false;
    if (w.format == WAVE_FORMAT_PCM) ok = Decode_Pcm(w, *pcm);
    else if (w.format == 0x11 /* WAVE_FORMAT_IMA_ADPCM */) ok = Decode_Ima_Adpcm(w, *pcm);
    if (ok) {
      pcm->complete = true;
      return pcm;
    }
    if (size == (size_t)-1) size = (size_t)Le32(static_cast<const U8 *>(image) + 4) + 8;
  }
#ifdef __APPLE__
  if (size != (size_t)-1) {
    ToolboxDecoder dec;
    AudioFileTypeID hint = Ends_With(name_hint, ".mp3") ? kAudioFileMP3Type : 0;
    auto fresh = std::make_shared<Pcm>();
    if (dec.Open(image, size, hint, *fresh)) {
      dec.Run(*fresh, nullptr);
      fresh->complete = true;
      if (fresh->frames > 0) return fresh;
    }
  }
#endif
  Set_Error("Unsupported sound format (%s)", name_hint ? name_hint : "memory image");
  return nullptr;
}

// Sound effects arrive as whole in-memory files that WWAudio keeps cached, and every play of a
// sound sets the file on a sample handle again. Miles decoded those lazily while mixing; this
// shim decodes up front, so without a cache every gunshot or footstep re-decoded its file on the
// game thread and the frame hitched. Decoded sounds are immutable once complete and are shared
// by every voice that plays them. Entries are keyed by the image address and checked against a
// signature of its bytes, since a freed buffer's address can be reused for a different file.
struct DecodeCacheEntry {
  size_t size = 0;
  uint64_t signature = 0;
  PcmPtr pcm;
  size_t bytes = 0;
  uint64_t last_use = 0;
};
constexpr size_t kDecodeCacheBytes = size_t(256) << 20;
std::mutex g_decode_cache_lock;
std::unordered_map<const void *, DecodeCacheEntry> g_decode_cache;
size_t g_decode_cache_total = 0;
uint64_t g_decode_cache_tick = 0;

uint64_t Image_Signature(const U8 *p, size_t size) {
  uint64_t h = 1469598103934665603ull ^ size;
  auto mix = [&h](U8 b) { h = (h ^ b) * 1099511628211ull; };
  size_t head = std::min<size_t>(size, 512);
  for (size_t i = 0; i < head; ++i) mix(p[i]);
  for (size_t i = size > 512 ? size - 512 : head; i < size; ++i) mix(p[i]);
  if (size > 1024) {
    size_t step = (size - 1024) / 256 + 1;
    for (size_t i = 512; i < size - 512; i += step) mix(p[i]);
  }
  return h;
}

PcmPtr Decode_Image_Cached(const void *image, size_t size, const char *name_hint) {
  const U8 *p = static_cast<const U8 *>(image);
  if (size == (size_t)-1) {
    if (std::memcmp(p, "RIFF", 4) != 0) return Decode_Image(image, size, name_hint);
    size = (size_t)Le32(p + 4) + 8;
  }
  uint64_t signature = Image_Signature(p, size);
  {
    std::lock_guard<std::mutex> guard(g_decode_cache_lock);
    auto it = g_decode_cache.find(image);
    if (it != g_decode_cache.end() && it->second.size == size && it->second.signature == signature) {
      it->second.last_use = ++g_decode_cache_tick;
      return it->second.pcm;
    }
  }
  PcmPtr pcm = Decode_Image(image, size, name_hint);
  if (!pcm) return pcm;
  std::lock_guard<std::mutex> guard(g_decode_cache_lock);
  DecodeCacheEntry &e = g_decode_cache[image];
  g_decode_cache_total -= e.bytes;
  e.size = size;
  e.signature = signature;
  e.pcm = pcm;
  e.bytes = pcm->blocks.size() * kBlockFrames * (size_t)pcm->channels * sizeof(float);
  e.last_use = ++g_decode_cache_tick;
  g_decode_cache_total += e.bytes;
  while (g_decode_cache_total > kDecodeCacheBytes && g_decode_cache.size() > 1) {
    auto oldest = g_decode_cache.end();
    for (auto i = g_decode_cache.begin(); i != g_decode_cache.end(); ++i)
      if (i->first != image && (oldest == g_decode_cache.end() || i->second.last_use < oldest->second.last_use)) oldest = i;
    if (oldest == g_decode_cache.end()) break;
    g_decode_cache_total -= oldest->second.bytes;
    g_decode_cache.erase(oldest); // voices still playing it keep their own reference
  }
  return pcm;
}

/* ================================================================ voices and mixer */
struct Voice {
  PcmPtr pcm;
  double pos = 0;  // in source frames
  bool playing = false;
  S32 volume = 127, pan = 64, rate = 0, loop_count = 1, loops_played = 0;
  SINTa user[8] = {};
  // 3D
  bool is_3d = false;
  float x = 0, y = 0, z = 0;
  float min_dist = 1, max_dist = 100;

  void Reset() {
    pcm.reset();
    pos = 0;
    playing = false;
    volume = 127;
    pan = 64;
    rate = 0;
    loop_count = 1;
    loops_played = 0;
  }
  int Rate() const { return rate > 0 ? rate : (pcm ? pcm->rate : 22050); }
};

} // namespace

struct _SAMPLE {
  Voice voice;
};
struct _STREAM {
  Voice voice;
  std::vector<U8> file; // the compressed file, kept alive for the decoder
  std::thread decoder;
  std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
};
struct h3DPOBJECT {
  bool is_listener = false;
  Voice voice; // unused for the listener
  float face[3] = {0, 0, 1}, up[3] = {0, 1, 0};
  SINTa user[8] = {};
};

namespace {

_DIG_DRIVER g_driver = {0};
bool g_driver_open = false;
SDL_AudioStream *g_device = nullptr;
std::set<_SAMPLE *> g_samples;
std::set<_STREAM *> g_streams;
std::set<h3DPOBJECT *> g_3d_samples;
h3DPOBJECT g_listener;
std::vector<float> g_mix;

AIL_file_open_callback g_open = nullptr;
AIL_file_close_callback g_close = nullptr;
AIL_file_seek_callback g_seek = nullptr;
AIL_file_read_callback g_read = nullptr;

// Equal-power gains for a pan in [0, 1] (0 = left).
void Pan_Gains(float pan, float &l, float &r) {
  float a = std::clamp(pan, 0.0f, 1.0f) * 1.5707963f;
  l = std::cos(a) * 1.41421356f;
  r = std::sin(a) * 1.41421356f;
  l = std::min(l, 1.0f);
  r = std::min(r, 1.0f);
}

void Gains_3D(const h3DPOBJECT &obj, float &l, float &r) {
  // Listener basis (Miles is left-handed: right = up x face).
  const h3DPOBJECT &L = g_listener;
  float fx = L.face[0], fy = L.face[1], fz = L.face[2];
  float ux = L.up[0], uy = L.up[1], uz = L.up[2];
  float rx = uy * fz - uz * fy, ry = uz * fx - ux * fz, rz = ux * fy - uy * fx;
  float rlen = std::sqrt(rx * rx + ry * ry + rz * rz);
  if (rlen > 0) {
    rx /= rlen;
    ry /= rlen;
    rz /= rlen;
  }
  float dx = obj.voice.x - L.voice.x, dy = obj.voice.y - L.voice.y, dz = obj.voice.z - L.voice.z;
  float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
  const Voice &v = obj.voice;
  float gain;
  if (dist > v.max_dist) gain = 0;
  else if (dist <= v.min_dist) gain = 1;
  else gain = v.min_dist / dist;
  float side = dist > 1e-4f ? (dx * rx + dy * ry + dz * rz) / dist : 0;
  // Close sounds should not snap hard left/right.
  if (dist < v.min_dist) side *= dist / std::max(v.min_dist, 1e-4f);
  Pan_Gains(0.5f + 0.5f * side, l, r);
  l *= gain;
  r *= gain;
}

// Mixes one voice into out (stereo). Returns false when it finished.
void Mix_Voice(Voice &v, float gl, float gr, float *out, int frames) {
  if (!v.playing || !v.pcm) return;
  Pcm &p = *v.pcm;
  const double step = (double)v.Rate() / kOutputRate;
  const float vol = std::clamp(v.volume, 0, 127) / 127.0f;
  gl *= vol;
  gr *= vol;
  for (int i = 0; i < frames; ++i) {
    size_t available = p.frames.load(std::memory_order_acquire);
    size_t f0 = (size_t)v.pos;
    if (f0 >= available) {
      if (!p.complete) return; // stream still decoding: wait (underrun, rare)
      // End of data: loop or stop.
      ++v.loops_played;
      if (available > 0 && (v.loop_count == 0 || v.loops_played < v.loop_count)) {
        v.pos -= (double)available;
        if (v.pos < 0) v.pos = 0;
        f0 = (size_t)v.pos;
      } else {
        v.playing = false;
        v.pos = (double)available;
        return;
      }
    }
    size_t f1 = f0 + 1 < available ? f0 + 1 : f0;
    float t = (float)(v.pos - (double)f0);
    float a, b;
    if (p.channels == 1) {
      float s = p.At(f0, 0) + (p.At(f1, 0) - p.At(f0, 0)) * t;
      a = s;
      b = s;
    } else {
      a = p.At(f0, 0) + (p.At(f1, 0) - p.At(f0, 0)) * t;
      b = p.At(f0, 1) + (p.At(f1, 1) - p.At(f0, 1)) * t;
    }
    out[2 * i] += a * gl;
    out[2 * i + 1] += b * gr;
    v.pos += step;
  }
}

void Stereo_Pan_Gains(const Voice &v, float &l, float &r) {
  float pan = std::clamp(v.pan, 0, 127) / 127.0f;
  if (v.pcm && v.pcm->channels == 2) { // balance
    l = std::min(1.0f, 2.0f * (1.0f - pan));
    r = std::min(1.0f, 2.0f * pan);
  } else {
    Pan_Gains(pan, l, r);
  }
}

void SDLCALL Mix_Callback(void *, SDL_AudioStream *stream, int additional, int) {
  int frames = additional / (int)(2 * sizeof(float));
  if (frames <= 0) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  g_mix.assign((size_t)frames * 2, 0.0f);
  float l, r;
  for (_SAMPLE *s : g_samples) {
    Stereo_Pan_Gains(s->voice, l, r);
    Mix_Voice(s->voice, l, r, g_mix.data(), frames);
  }
  for (_STREAM *s : g_streams) {
    Stereo_Pan_Gains(s->voice, l, r);
    Mix_Voice(s->voice, l, r, g_mix.data(), frames);
  }
  for (h3DPOBJECT *o : g_3d_samples) {
    if (!o->voice.playing) continue;
    Gains_3D(*o, l, r);
    Mix_Voice(o->voice, l, r, g_mix.data(), frames);
  }
  for (float &s : g_mix) s = std::clamp(s, -1.0f, 1.0f);
  SDL_PutAudioStreamData(stream, g_mix.data(), frames * (int)(2 * sizeof(float)));
}

void Ms_Position(const Voice &v, S32 *total, S32 *current) {
  S32 t = 0, c = 0;
  if (v.pcm && v.pcm->rate > 0) {
    // Streams report the decoded length so far until decoding completes.
    t = (S32)(v.pcm->frames.load() * 1000 / (size_t)v.pcm->rate);
    c = (S32)(v.pos * 1000.0 / v.pcm->rate);
  }
  if (total) *total = t;
  if (current) *current = c;
}

void Set_Ms_Position(Voice &v, S32 ms) {
  if (v.pcm) v.pos = std::max(0.0, (double)ms * v.pcm->rate / 1000.0);
}

void Start(Voice &v) {
  v.pos = 0;
  v.loops_played = 0;
  v.playing = v.pcm != nullptr;
}

} // namespace

/* ================================================================ API */
extern "C" {

void AIL_startup(void) {}
void AIL_shutdown(void) { AIL_waveOutClose(&g_driver); }
S32 AIL_set_preference(U32, S32) { return 0; }
char *AIL_last_error(void) { return g_last_error; }
void AIL_lock(void) { g_lock.lock(); }
void AIL_unlock(void) { g_lock.unlock(); }
void AIL_set_file_callbacks(AIL_file_open_callback o, AIL_file_close_callback c, AIL_file_seek_callback s,
                            AIL_file_read_callback r) {
  g_open = o;
  g_close = c;
  g_seek = s;
  g_read = r;
}
void AIL_stop_timer(HTIMER) {}
void AIL_release_timer_handle(HTIMER) {}

S32 AIL_WAV_info(void const *data, AILSOUNDINFO *info) {
  if (!data || !info) return 0;
  WavInfo w;
  if (!Parse_Wav(data, (size_t)-1, w)) return 0;
  std::memset(info, 0, sizeof(*info));
  info->format = w.format;
  info->channels = w.channels;
  info->rate = w.rate;
  info->bits = w.bits;
  info->block_size = w.block_align;
  info->data_ptr = w.data;
  info->initial_ptr = w.data;
  info->data_len = w.data_len;
  if (w.format == WAVE_FORMAT_PCM && w.bits && w.channels) info->samples = w.data_len / (U32)((w.bits / 8) * w.channels);
  else if (w.format == 0x11 && w.block_align && w.channels) {
    U32 per_block = w.samples_per_block ? w.samples_per_block : (w.block_align - 4 * w.channels) * 8 / (4 * w.channels) + 1;
    info->samples = (w.data_len / w.block_align) * per_block;
  }
  return 1;
}

/* ---------------------------------------------------------------- driver */
S32 AIL_waveOutOpen(HDIGDRIVER *driver, void *, S32, LPWAVEFORMAT) {
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (driver) *driver = nullptr;
  const char *env = std::getenv("REBEL_AUDIO");
  if (env && std::strcmp(env, "0") == 0) {
    Set_Error("Audio disabled (REBEL_AUDIO=0)");
    return -1;
  }
  if (!g_driver_open) {
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
      Set_Error("SDL audio: %s", SDL_GetError());
      return -1;
    }
    SDL_AudioSpec spec = {SDL_AUDIO_F32, 2, kOutputRate};
    g_device = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Mix_Callback, nullptr);
    if (!g_device) {
      Set_Error("SDL audio device: %s", SDL_GetError());
      return -1;
    }
    SDL_ResumeAudioStreamDevice(g_device);
    g_driver_open = true;
  }
  g_driver.emulated_ds = 0;
  if (driver) *driver = &g_driver;
  return AIL_NO_ERROR;
}

void AIL_waveOutClose(HDIGDRIVER) {
  SDL_AudioStream *device = nullptr;
  {
    std::lock_guard<std::recursive_mutex> guard(g_lock);
    device = g_device;
    g_device = nullptr;
    g_driver_open = false;
  }
  // Outside the lock: destroying the stream waits for a running callback, which takes it.
  if (device) SDL_DestroyAudioStream(device);
}

/* ---------------------------------------------------------------- 2D samples */
HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER) {
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  auto *s = new _SAMPLE;
  g_samples.insert(s);
  return s;
}
void AIL_release_sample_handle(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  g_samples.erase(s);
  delete s;
}
void AIL_init_sample(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  s->voice.Reset();
}
S32 AIL_set_named_sample_file(HSAMPLE s, C8 const *name, void const *image, U32 size, S32) {
  if (!s || !image) return 0;
  PcmPtr pcm = Decode_Image_Cached(image, size, name); // outside the lock: may take a while
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  s->voice.pcm = pcm;
  s->voice.pos = 0;
  s->voice.playing = false;
  return pcm ? 1 : 0;
}
void AIL_start_sample(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  Start(s->voice);
}
void AIL_stop_sample(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  s->voice.playing = false;
}
void AIL_resume_sample(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (s->voice.pcm) s->voice.playing = true;
}
void AIL_end_sample(HSAMPLE s) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  s->voice.playing = false;
  if (s->voice.pcm) s->voice.pos = (double)s->voice.pcm->frames.load();
}
void AIL_set_sample_volume(HSAMPLE s, S32 v) {
  if (s) s->voice.volume = v;
}
S32 AIL_sample_volume(HSAMPLE s) { return s ? s->voice.volume : 0; }
void AIL_set_sample_pan(HSAMPLE s, S32 p) {
  if (s) s->voice.pan = p;
}
S32 AIL_sample_pan(HSAMPLE s) { return s ? s->voice.pan : 64; }
void AIL_set_sample_playback_rate(HSAMPLE s, S32 r) {
  if (s) s->voice.rate = r;
}
S32 AIL_sample_playback_rate(HSAMPLE s) { return s ? s->voice.Rate() : 22050; }
void AIL_set_sample_loop_count(HSAMPLE s, S32 c) {
  if (s) s->voice.loop_count = c;
}
S32 AIL_sample_loop_count(HSAMPLE s) { return s ? s->voice.loop_count : 1; }
void AIL_sample_ms_position(HSAMPLE s, S32 *total, S32 *current) {
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (s) Ms_Position(s->voice, total, current);
  else Ms_Position(Voice(), total, current);
}
void AIL_set_sample_ms_position(HSAMPLE s, S32 ms) {
  if (!s) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  Set_Ms_Position(s->voice, ms);
}
void AIL_set_sample_user_data(HSAMPLE s, U32 i, SINTa v) {
  if (s && i < 8) s->voice.user[i] = v;
}
SINTa AIL_sample_user_data(HSAMPLE s, U32 i) { return (s && i < 8) ? s->voice.user[i] : 0; }
void AIL_set_sample_processor(HSAMPLE, SAMPLESTAGE, HPROVIDER) {}
void AIL_set_filter_sample_preference(HSAMPLE, C8 const *, void const *) {}
S32 AIL_enumerate_filters(HPROENUM *, HPROVIDER *, C8 **) { return 0; }

/* ---------------------------------------------------------------- streams */
HSTREAM AIL_open_stream(HDIGDRIVER, char const *filename, S32) {
  if (!filename || !g_open || !g_read) return nullptr;
  // Read the whole (compressed) file on the calling thread: the file callbacks belong to the
  // engine's file system, which is not used from other threads.
  MILES_FILE_HANDLE fh = 0;
  if (!g_open(filename, &fh)) {
    Set_Error("Cannot open stream %s", filename);
    return nullptr;
  }
  auto *st = new _STREAM;
  S32 size = g_seek ? g_seek(fh, 0, AIL_FILE_SEEK_END) : 0;
  if (g_seek) g_seek(fh, 0, AIL_FILE_SEEK_BEGIN);
  if (size > 0) {
    st->file.resize((size_t)size);
    st->file.resize(g_read(fh, st->file.data(), (U32)size));
  } else {
    U8 buf[65536];
    for (U32 n; (n = g_read(fh, buf, sizeof(buf))) > 0;) st->file.insert(st->file.end(), buf, buf + n);
  }
  if (g_close) g_close(fh);

  // WAV streams decode at once (cheap); compressed ones in the background.
  WavInfo w;
  if (Parse_Wav(st->file.data(), st->file.size(), w) && (w.format == WAVE_FORMAT_PCM || w.format == 0x11)) {
    st->voice.pcm = Decode_Image(st->file.data(), st->file.size(), filename);
  }
#ifdef __APPLE__
  else {
    auto pcm = std::make_shared<Pcm>();
    auto dec = std::make_shared<ToolboxDecoder>();
    dec->owned = std::move(st->file);
    AudioFileTypeID hint = Ends_With(filename, ".mp3") ? kAudioFileMP3Type : 0;
    if (dec->Open(dec->owned.data(), dec->owned.size(), hint, *pcm)) {
      st->voice.pcm = pcm;
      auto cancel = st->cancel;
      st->decoder = std::thread([dec, pcm, cancel] {
        dec->Run(*pcm, &g_lock, cancel.get());
        pcm->complete = true;
      });
    }
  }
#endif
  if (!st->voice.pcm) {
    Set_Error("Unsupported stream format (%s)", filename);
    if (st->decoder.joinable()) st->decoder.join();
    delete st;
    return nullptr;
  }
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  g_streams.insert(st);
  return st;
}
HSTREAM AIL_open_stream_by_sample(HDIGDRIVER driver, HSAMPLE, char const *filename, S32 mem) {
  return AIL_open_stream(driver, filename, mem);
}
void AIL_close_stream(HSTREAM st) {
  if (!st) return;
  {
    std::lock_guard<std::recursive_mutex> guard(g_lock);
    g_streams.erase(st);
  }
  // Do not wait for the decoder: WWAudio closes streams while it holds AIL_lock, and the
  // decoder takes that lock to grow its buffer. It owns its data and stops at the next chunk.
  st->cancel->store(true);
  if (st->decoder.joinable()) st->decoder.detach();
  delete st;
}
void AIL_start_stream(HSTREAM st) {
  if (!st) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  Start(st->voice);
}
void AIL_pause_stream(HSTREAM st, S32 onoff) {
  if (!st) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  st->voice.playing = !onoff && st->voice.pcm;
}
void AIL_set_stream_volume(HSTREAM st, S32 v) {
  if (st) st->voice.volume = v;
}
S32 AIL_stream_volume(HSTREAM st) { return st ? st->voice.volume : 0; }
void AIL_set_stream_pan(HSTREAM st, S32 p) {
  if (st) st->voice.pan = p;
}
S32 AIL_stream_pan(HSTREAM st) { return st ? st->voice.pan : 64; }
void AIL_set_stream_playback_rate(HSTREAM st, S32 r) {
  if (st) st->voice.rate = r;
}
S32 AIL_stream_playback_rate(HSTREAM st) { return st ? st->voice.Rate() : 22050; }
void AIL_set_stream_loop_count(HSTREAM st, S32 c) {
  if (st) st->voice.loop_count = c;
}
S32 AIL_stream_loop_count(HSTREAM st) { return st ? st->voice.loop_count : 1; }
void AIL_set_stream_loop_block(HSTREAM, S32, S32) {} // whole-file loops only
void AIL_stream_ms_position(HSTREAM st, S32 *total, S32 *current) {
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (st) Ms_Position(st->voice, total, current);
  else Ms_Position(Voice(), total, current);
}
void AIL_set_stream_ms_position(HSTREAM st, S32 ms) {
  if (!st) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  Set_Ms_Position(st->voice, ms);
}

/* ---------------------------------------------------------------- 3D */
// One software provider. Its name contains "Fast", which WWAudio picks as DRIVER3D_PSEUDO.
S32 AIL_enumerate_3D_providers(HPROENUM *next, HPROVIDER *dest, C8 **name) {
  static char provider_name[] = "Miles Fast 2D Positional Audio";
  if (!next || *next != HPROENUM_FIRST) return 0;
  *next = 1;
  if (dest) *dest = 1;
  if (name) *name = provider_name;
  return 1;
}
M3DRESULT AIL_open_3D_provider(HPROVIDER provider) { return provider == 1 && g_driver_open ? M3D_NOERR : -1; }
void AIL_close_3D_provider(HPROVIDER) {}
void AIL_set_3D_speaker_type(HPROVIDER, S32) {}
H3DPOBJECT AIL_3D_open_listener(HPROVIDER) {
  g_listener.is_listener = true;
  return &g_listener;
}

H3DSAMPLE AIL_allocate_3D_sample_handle(HPROVIDER) {
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  auto *o = new h3DPOBJECT;
  o->voice.is_3d = true;
  g_3d_samples.insert(o);
  return o;
}
void AIL_release_3D_sample_handle(H3DSAMPLE o) {
  if (!o || o->is_listener) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  g_3d_samples.erase(o);
  delete o;
}
U32 AIL_set_3D_sample_file(H3DSAMPLE o, void const *image) {
  if (!o || !image) return 0;
  PcmPtr pcm = Decode_Image_Cached(image, (size_t)-1, "3d.wav");
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  o->voice.pcm = pcm;
  o->voice.pos = 0;
  o->voice.playing = false;
  o->voice.loop_count = 1;
  return pcm ? 1 : 0;
}
void AIL_start_3D_sample(H3DSAMPLE o) {
  if (!o) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  Start(o->voice);
}
void AIL_stop_3D_sample(H3DSAMPLE o) {
  if (!o) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  o->voice.playing = false;
}
void AIL_resume_3D_sample(H3DSAMPLE o) {
  if (!o) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (o->voice.pcm) o->voice.playing = true;
}
void AIL_end_3D_sample(H3DSAMPLE o) {
  if (!o) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  o->voice.playing = false;
  if (o->voice.pcm) o->voice.pos = (double)o->voice.pcm->frames.load();
}
void AIL_set_3D_sample_volume(H3DSAMPLE o, S32 v) {
  if (o) o->voice.volume = v;
}
S32 AIL_3D_sample_volume(H3DSAMPLE o) { return o ? o->voice.volume : 0; }
void AIL_set_3D_sample_playback_rate(H3DSAMPLE o, S32 r) {
  if (o) o->voice.rate = r;
}
S32 AIL_3D_sample_playback_rate(H3DSAMPLE o) { return o ? o->voice.Rate() : 22050; }
void AIL_set_3D_sample_loop_count(H3DSAMPLE o, U32 c) {
  if (o) o->voice.loop_count = (S32)c;
}
U32 AIL_3D_sample_loop_count(H3DSAMPLE o) { return o ? (U32)o->voice.loop_count : 1; }
// Offsets and lengths are in bytes of the original data, like Miles.
void AIL_set_3D_sample_offset(H3DSAMPLE o, U32 offset) {
  if (!o) return;
  std::lock_guard<std::recursive_mutex> guard(g_lock);
  if (o->voice.pcm) o->voice.pos = (double)(offset / (U32)std::max(1, o->voice.pcm->src_bytes_per_frame));
}
U32 AIL_3D_sample_offset(H3DSAMPLE o) {
  if (!o || !o->voice.pcm) return 0;
  return (U32)o->voice.pos * (U32)o->voice.pcm->src_bytes_per_frame;
}
U32 AIL_3D_sample_length(H3DSAMPLE o) {
  if (!o || !o->voice.pcm) return 0;
  return (U32)(o->voice.pcm->frames.load() * (size_t)o->voice.pcm->src_bytes_per_frame);
}
void AIL_set_3D_sample_distances(H3DSAMPLE o, F32 max_dist, F32 min_dist) {
  if (!o) return;
  o->voice.max_dist = max_dist > 0 ? max_dist : 1;
  o->voice.min_dist = std::clamp(min_dist, 0.01f, o->voice.max_dist);
}
void AIL_set_3D_sample_effects_level(H3DSAMPLE, F32) {}

void AIL_set_3D_position(H3DPOBJECT o, F32 x, F32 y, F32 z) {
  if (!o) return;
  o->voice.x = x;
  o->voice.y = y;
  o->voice.z = z;
}
void AIL_set_3D_orientation(H3DPOBJECT o, F32 xf, F32 yf, F32 zf, F32 xu, F32 yu, F32 zu) {
  if (!o) return;
  o->face[0] = xf;
  o->face[1] = yf;
  o->face[2] = zf;
  o->up[0] = xu;
  o->up[1] = yu;
  o->up[2] = zu;
}
void AIL_set_3D_velocity_vector(H3DPOBJECT, F32, F32, F32) {} // no Doppler
void AIL_set_3D_object_user_data(H3DPOBJECT o, U32 i, SINTa v) {
  if (o && i < 8) o->user[i] = v;
}
SINTa AIL_3D_object_user_data(H3DPOBJECT o, U32 i) { return (o && i < 8) ? o->user[i] : 0; }

} // extern "C"
