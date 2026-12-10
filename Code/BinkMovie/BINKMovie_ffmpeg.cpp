/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Movie player for the .BIK cinematics, built on FFmpeg's Bink decoders instead of the
** proprietary Bink SDK. It keeps the original BINKMovie interface and behaviour: the movie is
** drawn as a full-screen textured quad by Render2DClass, subtitles come from data\subtitle.ini
** through SubTitleManagerClass, and the movie is complete after its last video frame.
**
** Sound goes to its own SDL audio stream, since the game turns its own audio off while a movie
** plays (WWAudioClass::Temp_Disable_Audio). The audio stream is the clock while it has sound to
** play; when the soundtrack ends (or there is none) a wall clock takes over.
*/
#include "BINKMovie.h"

#include "dx8wrapper.h"
#include "rect.h"
#include "render2d.h"
#include "subtitlemanager.h"
#include "texture.h"
#include "wwdebug.h"

#include <SDL3/SDL.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <deque>
#include <string>
#include <vector>

namespace {

// Windows path from the game ("DATA\\MOVIES\\R_INTRO.BIK") to an existing POSIX path, matching
// each component without regard to case, since data folders copied from Windows vary in case.
std::string Resolve_Path(const char *windows_path) {
  std::string path = windows_path ? windows_path : "";
  for (char &c : path) {
    if (c == '\\') c = '/';
  }
  struct stat st;
  if (stat(path.c_str(), &st) == 0) return path;

  std::string resolved = path.empty() || path[0] != '/' ? "." : "";
  size_t start = path.empty() || path[0] != '/' ? 0 : 1;
  while (start <= path.size()) {
    size_t end = path.find('/', start);
    if (end == std::string::npos) end = path.size();
    std::string part = path.substr(start, end - start);
    start = end + 1;
    if (part.empty() || part == ".") continue;
    std::string match;
    if (DIR *dir = opendir(resolved.empty() ? "/" : resolved.c_str())) {
      while (dirent *entry = readdir(dir)) {
        if (strcasecmp(entry->d_name, part.c_str()) == 0) {
          match = entry->d_name;
          break;
        }
      }
      closedir(dir);
    }
    if (match.empty()) return path; // not found: let the caller report the original name
    resolved += "/" + match;
  }
  return resolved;
}

class FFmpegMovie {
public:
  FFmpegMovie(const char *filename, const char *subtitlename, FontCharsClass *font);
  ~FFmpegMovie();

  bool Is_Open() const { return Format != nullptr && Video != nullptr; }
  void Update();
  void Render();
  bool Is_Complete();

private:
  bool Read_Packet();
  void Decode_Audio(AVPacket *packet);
  bool Decode_Next_Video_Frame();
  double Clock();
  void Upload_Frame();

  AVFormatContext *Format = nullptr;
  AVCodecContext *Video = nullptr;
  AVCodecContext *Audio = nullptr;
  int VideoIndex = -1;
  int AudioIndex = -1;
  double VideoTimeBase = 0;
  double FrameDuration = 1.0 / 15.0;

  std::deque<AVPacket *> VideoPackets;
  AVFrame *Pending = nullptr; // decoded, waiting for its time
  AVFrame *Shown = nullptr;   // the frame on screen
  bool HavePending = false;
  bool HaveShown = false;
  bool ShownDirty = false;
  double ShownTime = -1;
  bool DemuxDone = false;
  bool VideoDone = false;

  SDL_AudioStream *AudioStream = nullptr;
  int AudioChannels = 0;
  int AudioRate = 0;
  double AudioPushed = 0; // seconds of sound handed to SDL
  std::vector<float> AudioScratch;

  Uint64 WallStart = 0;
  double AudioClock = 0;
  Uint64 AudioClockWall = 0;
  bool AudioClockValid = false;

  SwsContext *Scaler = nullptr;
  TextureClass *Texture = nullptr;
  int TextureSize = 0;
  RectClass UV;
  Render2DClass Renderer;
  SubTitleManagerClass *SubTitles = nullptr;
};

FFmpegMovie::FFmpegMovie(const char *filename, const char *subtitlename, FontCharsClass *font) {
  std::string path = Resolve_Path(filename);
  if (avformat_open_input(&Format, path.c_str(), nullptr, nullptr) < 0) {
    WWDEBUG_SAY(("BINKMovie: cannot open %s\n", path.c_str()));
    Format = nullptr;
    return;
  }
  if (avformat_find_stream_info(Format, nullptr) < 0) {
    WWDEBUG_SAY(("BINKMovie: no stream info in %s\n", path.c_str()));
    return;
  }

  auto open_decoder = [this](int index) -> AVCodecContext * {
    AVStream *stream = Format->streams[index];
    const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) return nullptr;
    AVCodecContext *context = avcodec_alloc_context3(codec);
    if (!context) return nullptr;
    if (avcodec_parameters_to_context(context, stream->codecpar) < 0 || avcodec_open2(context, codec, nullptr) < 0) {
      avcodec_free_context(&context);
      return nullptr;
    }
    return context;
  };

  VideoIndex = av_find_best_stream(Format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (VideoIndex >= 0) Video = open_decoder(VideoIndex);
  if (!Video) {
    WWDEBUG_SAY(("BINKMovie: no playable video in %s\n", path.c_str()));
    return;
  }
  AVStream *vstream = Format->streams[VideoIndex];
  VideoTimeBase = av_q2d(vstream->time_base);
  AVRational rate = vstream->avg_frame_rate.num ? vstream->avg_frame_rate : vstream->r_frame_rate;
  if (rate.num > 0 && rate.den > 0) FrameDuration = 1.0 / av_q2d(rate);

  AudioIndex = av_find_best_stream(Format, AVMEDIA_TYPE_AUDIO, -1, VideoIndex, nullptr, 0);
  if (AudioIndex >= 0) Audio = open_decoder(AudioIndex);
  if (Audio) {
    AudioChannels = Audio->ch_layout.nb_channels;
    AudioRate = Audio->sample_rate;
    if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO)) {
      SDL_AudioSpec spec = {SDL_AUDIO_F32, AudioChannels, AudioRate};
      AudioStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
      if (AudioStream) SDL_ResumeAudioStreamDevice(AudioStream);
    }
    if (!AudioStream) WWDEBUG_SAY(("BINKMovie: no audio output (%s)\n", SDL_GetError()));
  }

  Pending = av_frame_alloc();
  Shown = av_frame_alloc();

  // One power-of-two texture holds the whole frame (800x600 goes in 1024x1024).
  int w = Video->width, h = Video->height;
  TextureSize = 1;
  while (TextureSize < w || TextureSize < h) TextureSize <<= 1;
  Texture = new TextureClass(TextureSize, TextureSize, WW3D_FORMAT_X8R8G8B8, TextureClass::MIP_LEVELS_1, TextureClass::POOL_MANAGED,
                             false);
  // Sample pixel centres only, so bilinear filtering never reaches the unused part.
  UV = RectClass(0.5f / TextureSize, 0.5f / TextureSize, (w - 0.5f) / TextureSize, (h - 0.5f) / TextureSize);
  Scaler = sws_getContext(w, h, Video->pix_fmt, w, h, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);

  Renderer.Reset();
  if (subtitlename && font) {
    SubTitles = SubTitleManagerClass::Create(filename, subtitlename, font);
  }
  WWDEBUG_SAY(("BINKMovie: playing %s (%dx%d, %.2f fps, %s)\n", path.c_str(), w, h, 1.0 / FrameDuration,
               AudioStream ? "with sound" : "no sound"));
}

FFmpegMovie::~FFmpegMovie() {
  if (AudioStream) SDL_DestroyAudioStream(AudioStream);
  for (AVPacket *packet : VideoPackets) av_packet_free(&packet);
  av_frame_free(&Pending);
  av_frame_free(&Shown);
  if (Scaler) sws_freeContext(Scaler);
  avcodec_free_context(&Video);
  avcodec_free_context(&Audio);
  if (Format) avformat_close_input(&Format);
  REF_PTR_RELEASE(Texture);
  delete SubTitles;
}

// Reads one packet: video goes to the queue, audio is decoded and queued for SDL right away.
bool FFmpegMovie::Read_Packet() {
  if (DemuxDone) return false;
  AVPacket *packet = av_packet_alloc();
  if (av_read_frame(Format, packet) < 0) {
    av_packet_free(&packet);
    DemuxDone = true;
    if (Audio) Decode_Audio(nullptr);
    return false;
  }
  if (packet->stream_index == VideoIndex) {
    VideoPackets.push_back(packet);
    return true;
  }
  if (packet->stream_index == AudioIndex && Audio) Decode_Audio(packet);
  av_packet_free(&packet);
  return true;
}

void FFmpegMovie::Decode_Audio(AVPacket *packet) {
  if (avcodec_send_packet(Audio, packet) < 0) return;
  AVFrame *frame = av_frame_alloc();
  while (avcodec_receive_frame(Audio, frame) == 0) {
    int channels = frame->ch_layout.nb_channels;
    int samples = frame->nb_samples;
    if (AudioStream && channels == AudioChannels && samples > 0) {
      AudioScratch.resize((size_t)samples * channels);
      auto format = (AVSampleFormat)frame->format;
      for (int s = 0; s < samples; ++s) {
        for (int c = 0; c < channels; ++c) {
          float v = 0;
          switch (format) {
          case AV_SAMPLE_FMT_FLT: v = ((const float *)frame->data[0])[s * channels + c]; break;
          case AV_SAMPLE_FMT_FLTP: v = ((const float *)frame->data[c])[s]; break;
          case AV_SAMPLE_FMT_S16: v = ((const int16_t *)frame->data[0])[s * channels + c] / 32768.0f; break;
          case AV_SAMPLE_FMT_S16P: v = ((const int16_t *)frame->data[c])[s] / 32768.0f; break;
          default: break;
          }
          AudioScratch[(size_t)s * channels + c] = v;
        }
      }
      SDL_PutAudioStreamData(AudioStream, AudioScratch.data(), (int)(AudioScratch.size() * sizeof(float)));
      AudioPushed += (double)samples / AudioRate;
    }
    av_frame_unref(frame);
  }
  av_frame_free(&frame);
}

bool FFmpegMovie::Decode_Next_Video_Frame() {
  while (true) {
    int result = avcodec_receive_frame(Video, Pending);
    if (result == 0) return true;
    if (result == AVERROR_EOF) return false;
    // Needs input.
    while (VideoPackets.empty() && Read_Packet()) {
    }
    if (VideoPackets.empty()) {
      avcodec_send_packet(Video, nullptr); // drain
      if (avcodec_receive_frame(Video, Pending) == 0) return true;
      return false;
    }
    AVPacket *packet = VideoPackets.front();
    VideoPackets.pop_front();
    avcodec_send_packet(Video, packet);
    av_packet_free(&packet);
  }
}

double FFmpegMovie::Clock() {
  Uint64 now = SDL_GetTicksNS();
  if (WallStart == 0) WallStart = now;
  if (AudioStream) {
    int queued = SDL_GetAudioStreamQueued(AudioStream);
    bool sound_left = queued > 0 || !DemuxDone;
    if (sound_left && AudioPushed > 0) {
      double played = AudioPushed - (double)queued / (sizeof(float) * AudioChannels * AudioRate);
      AudioClock = played > 0 ? played : 0;
      AudioClockWall = now;
      AudioClockValid = true;
      return AudioClock;
    }
    if (AudioClockValid) return AudioClock + (now - AudioClockWall) / 1e9;
  }
  return (now - WallStart) / 1e9;
}

void FFmpegMovie::Update() {
  if (!Is_Open() || VideoDone) return;

  // Keep about half a second of sound queued ahead of the picture.
  if (AudioStream) {
    while (!DemuxDone && AudioPushed - Clock() < 0.5 && VideoPackets.size() < 120) Read_Packet();
  }

  double now = Clock();
  while (true) {
    if (!HavePending) {
      HavePending = Decode_Next_Video_Frame();
      if (!HavePending) {
        VideoDone = true;
        break;
      }
    }
    double pts = Pending->best_effort_timestamp != AV_NOPTS_VALUE ? Pending->best_effort_timestamp * VideoTimeBase
                                                                   : (ShownTime < 0 ? 0 : ShownTime + FrameDuration);
    if (HaveShown && pts > now) break;
    av_frame_unref(Shown);
    av_frame_move_ref(Shown, Pending);
    HavePending = false;
    HaveShown = true;
    ShownDirty = true;
    ShownTime = pts;
  }
}

void FFmpegMovie::Upload_Frame() {
  DX_IDirect3DTexture *d3d_texture = Texture ? Texture->Peek_DX8_Texture() : nullptr;
  if (!d3d_texture || !Scaler) return;
  D3DLOCKED_RECT locked;
  if (FAILED(d3d_texture->LockRect(0, &locked, nullptr, 0))) return;
  uint8_t *dst[4] = {(uint8_t *)locked.pBits, nullptr, nullptr, nullptr};
  int dst_stride[4] = {(int)locked.Pitch, 0, 0, 0};
  sws_scale(Scaler, Shown->data, Shown->linesize, 0, Video->height, dst, dst_stride);
  d3d_texture->UnlockRect(0);
}

void FFmpegMovie::Render() {
  if (!Is_Open()) return;
  if (ShownDirty && HaveShown) {
    Upload_Frame();
    ShownDirty = false;
  }
  if (HaveShown) {
    Renderer.Reset();
    Renderer.Set_Texture(Texture);
    Renderer.Set_Coordinate_Range(RectClass(0.0f, 0.0f, 1.0f, 1.0f));
    Renderer.Add_Quad(RectClass(0.0f, 0.0f, 1.0f, 1.0f), UV, 0xffffffff);
    Renderer.Render();
  }
  if (SubTitles) {
    // Bink time in the original: frame number times 60 / frame rate, i.e. 1/60 s ticks.
    SubTitles->Process((unsigned long)(Clock() * 60.0));
    SubTitles->Render();
  }
}

bool FFmpegMovie::Is_Complete() {
  if (!Is_Open()) return true;
  return VideoDone && Clock() >= ShownTime + FrameDuration;
}

FFmpegMovie *CurrentMovie = nullptr;

} // namespace

void BINKMovie::Play(const char *filename, const char *subtitlename, FontCharsClass *font) {
  Stop();
  CurrentMovie = new FFmpegMovie(filename, subtitlename, font);
}
void BINKMovie::Stop() {
  delete CurrentMovie;
  CurrentMovie = nullptr;
}
void BINKMovie::Update() {
  if (CurrentMovie) CurrentMovie->Update();
}
void BINKMovie::Render() {
  if (CurrentMovie) CurrentMovie->Render();
}
void BINKMovie::Init() {}
void BINKMovie::Shutdown() { Stop(); }
bool BINKMovie::Is_Complete() { return CurrentMovie ? CurrentMovie->Is_Complete() : true; }
