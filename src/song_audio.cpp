// rb2 - the audio of imported songs (docs/song-import.md).

#include "song_audio.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <numbers>
#include <string_view>

#include <vorbis/vorbisenc.h>
#include <vorbis/vorbisfile.h>

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavutil/channel_layout.h"
#include "libavutil/opt.h"
#include "libswresample/swresample.h"
extern AVCodec ff_opus_decoder;
extern AVCodec ff_mp3float_decoder;
}

namespace rb2::audio {
namespace {

Sound Failed(std::string why) {
  Sound sound;
  sound.error = std::move(why);
  return sound;
}

void Cut(Sound& sound, size_t from, size_t length) {
  for (auto& channel : sound.channels) {
    channel.erase(channel.begin(), channel.begin() + ptrdiff_t(std::min(from, channel.size())));
    if (channel.size() > length) channel.resize(length);
  }
}

// One of FFmpeg's decoders for sound, both of which give a plane of floats a channel.
class Decoder {
 public:
  explicit Decoder(const AVCodec& codec, std::span<const uint8_t> head = {}) : context_(avcodec_alloc_context3(&codec)) {
    context_->thread_count = 1;
    context_->request_sample_fmt = AV_SAMPLE_FMT_FLTP;
    if (!head.empty()) {
      context_->extradata = static_cast<uint8_t*>(av_mallocz(head.size() + AV_INPUT_BUFFER_PADDING_SIZE));
      std::memcpy(context_->extradata, head.data(), head.size());
      context_->extradata_size = int(head.size());
    }
    av_log_set_level(AV_LOG_FATAL);
    open_ = avcodec_open2(context_, &codec, nullptr) >= 0;
  }
  ~Decoder() {
    av_frame_free(&frame_);
    av_packet_free(&packet_);
    avcodec_free_context(&context_);
  }
  Decoder(const Decoder&) = delete;
  Decoder& operator=(const Decoder&) = delete;

  bool Open() const { return open_; }

  // Adds the packet's samples to `out`; false if it is damaged.
  bool Decode(std::span<const uint8_t> data, Sound& out) {
    bytes_.assign(data.begin(), data.end());
    bytes_.resize(data.size() + AV_INPUT_BUFFER_PADDING_SIZE);
    packet_->data = bytes_.data();
    packet_->size = int(data.size());
    bool good = avcodec_send_packet(context_, packet_) >= 0;
    while (avcodec_receive_frame(context_, frame_) >= 0) {
      if (frame_->format != AV_SAMPLE_FMT_FLTP || frame_->channels < 1) return false;
      if (out.channels.empty()) {
        out.channels.resize(size_t(std::min(2, frame_->channels)));
        out.rate = frame_->sample_rate;
      }
      if (frame_->sample_rate != out.rate) return false;
      for (size_t c = 0; c < out.channels.size(); ++c) {
        const float* plane = reinterpret_cast<const float*>(frame_->extended_data[std::min(int(c), frame_->channels - 1)]);
        out.channels[c].insert(out.channels[c].end(), plane, plane + frame_->nb_samples);
      }
    }
    return good;
  }

 private:
  AVCodecContext* context_;
  AVPacket* packet_ = av_packet_alloc();
  AVFrame* frame_ = av_frame_alloc();
  std::vector<uint8_t> bytes_;
  bool open_ = false;
};

struct SyncState {
  ogg_sync_state sync;
  ogg_stream_state stream;
  bool begun = false;
  SyncState() { ogg_sync_init(&sync); }
  ~SyncState() {
    if (begun) ogg_stream_clear(&stream);
    ogg_sync_clear(&sync);
  }
};

Sound ReadOpus(std::span<const uint8_t> file) {
  SyncState s;
  char* buffer = ogg_sync_buffer(&s.sync, long(file.size()));
  std::memcpy(buffer, file.data(), file.size());
  ogg_sync_wrote(&s.sync, long(file.size()));
  Sound sound;
  std::unique_ptr<Decoder> decoder;
  ogg_page page;
  ogg_packet packet;
  int64_t end = 0, number = 0, damaged = 0;
  size_t skip = 0;
  float gain = 1;
  while (ogg_sync_pageout(&s.sync, &page) != 0) {
    if (!page.header) continue;
    if (!s.begun) {
      ogg_stream_init(&s.stream, ogg_page_serialno(&page));
      s.begun = true;
    }
    if (ogg_stream_pagein(&s.stream, &page) != 0) continue;  // another stream's
    if (const int64_t at = ogg_page_granulepos(&page); at > end) end = at;
    for (int got; (got = ogg_stream_packetout(&s.stream, &packet)) != 0;) {
      if (got < 0) {
        ++damaged;
        continue;
      }
      const std::span<const uint8_t> data(packet.packet, size_t(packet.bytes));
      if (number++ == 0) {
        if (data.size() < 19 || std::memcmp(data.data(), "OpusHead", 8) != 0) return Failed("not Opus");
        if (data[18] != 0) return Failed("Opus with more than two channels");
        skip = size_t(data[10] | data[11] << 8);
        gain = std::pow(10.0f, float(int16_t(data[16] | data[17] << 8)) / 256 / 20);
        // Both are applied here, once: FFmpeg's decoder does the same with what its header says.
        std::vector<uint8_t> head(data.begin(), data.end());
        head[10] = head[11] = head[16] = head[17] = 0;
        decoder = std::make_unique<Decoder>(ff_opus_decoder, head);
        if (!decoder->Open()) return Failed("the Opus decoder did not start");
      } else if (number > 2) {
        damaged += !decoder->Decode(data, sound);
      }
    }
  }
  if (sound.Length() == 0) return Failed("no sound in the Opus file");
  if (damaged) return Failed(std::to_string(damaged) + " damaged Opus packets");
  Cut(sound, skip, end > int64_t(skip) ? size_t(end) - skip : 0);
  if (gain != 1) {
    for (auto& channel : sound.channels) {
      for (float& v : channel) v *= gain;
    }
  }
  return sound;
}

Sound ReadVorbis(std::span<const uint8_t> file) {
  struct Place {
    std::span<const uint8_t> data;
    size_t at;
  } place{file, 0};
  const ov_callbacks calls{
      [](void* to, size_t size, size_t count, void* from) -> size_t {
        Place& p = *static_cast<Place*>(from);
        const size_t n = std::min(size * count, p.data.size() - p.at);
        std::memcpy(to, p.data.data() + p.at, n);
        p.at += n;
        return size ? n / size : 0;
      },
      [](void* from, ogg_int64_t by, int whence) -> int {
        Place& p = *static_cast<Place*>(from);
        const int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? int64_t(p.at) : int64_t(p.data.size());
        if (base + by < 0 || base + by > int64_t(p.data.size())) return -1;
        p.at = size_t(base + by);
        return 0;
      },
      nullptr, [](void* from) -> long { return long(static_cast<Place*>(from)->at); }};
  OggVorbis_File vorbis;
  if (ov_open_callbacks(&place, &vorbis, nullptr, 0, calls) != 0) return Failed("not Vorbis");
  Sound sound;
  sound.rate = int(ov_info(&vorbis, -1)->rate);
  sound.channels.resize(size_t(ov_info(&vorbis, -1)->channels));
  float** planes = nullptr;
  int section = 0;
  for (long n; (n = ov_read_float(&vorbis, &planes, 4096, &section)) != 0;) {
    if (n < 0) continue;  // a hole: as players do
    if (ov_info(&vorbis, -1)->channels != int(sound.channels.size()) || ov_info(&vorbis, -1)->rate != sound.rate) {
      sound.error = "a Vorbis file of different parts";
      break;
    }
    for (size_t c = 0; c < sound.channels.size(); ++c) sound.channels[c].insert(sound.channels[c].end(), planes[c], planes[c] + n);
  }
  ov_clear(&vorbis);
  if (sound.Length() == 0) return Failed("no sound in the Vorbis file");
  return sound;
}

// The header of a frame of MPEG audio, layer III.
struct Frame {
  size_t bytes = 0;  // 0: none here
  int samples = 0, channels = 0, rate = 0;
  bool first_version = false;
};
Frame FrameAt(std::span<const uint8_t> d, size_t at) {
  static constexpr int kRates[2][16] = {{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
                                        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}};
  static constexpr int kSamples[] = {44100, 48000, 32000};
  Frame f;
  if (at + 4 > d.size() || d[at] != 0xFF || (d[at + 1] & 0xE0) != 0xE0 || (d[at + 1] >> 1 & 3) != 1) return f;
  const int version = d[at + 1] >> 3 & 3, bitrate = kRates[version != 3][d[at + 2] >> 4], rate = d[at + 2] >> 2 & 3;
  if (version == 1 || bitrate == 0 || rate == 3) return f;
  f.first_version = version == 3;
  f.rate = kSamples[rate] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
  f.samples = f.first_version ? 1152 : 576;
  f.channels = d[at + 3] >> 6 == 3 ? 1 : 2;
  f.bytes = size_t(f.samples / 8 * bitrate * 1000 / f.rate + (d[at + 2] >> 1 & 1));
  return f;
}

Sound ReadMp3(std::span<const uint8_t> file) {
  constexpr size_t kDecoderDelay = 529;
  size_t at = 0;
  if (file.size() > 10 && std::memcmp(file.data(), "ID3", 3) == 0) {
    at = 10 + (size_t(file[6] & 0x7F) << 21 | size_t(file[7] & 0x7F) << 14 | size_t(file[8] & 0x7F) << 7 | (file[9] & 0x7F));
  }
  Decoder decoder(ff_mp3float_decoder);
  if (!decoder.Open()) return Failed("the MP3 decoder did not start");
  Sound sound;
  size_t skip = kDecoderDelay, pad = 0;
  bool first = true;
  int damaged = 0;
  while (at + 4 <= file.size()) {
    const Frame f = FrameAt(file, at);
    if (f.bytes == 0 || (first && at + f.bytes < file.size() && FrameAt(file, at + f.bytes).bytes == 0)) {
      ++at;
      continue;
    }
    if (at + f.bytes > file.size()) break;
    const auto data = file.subspan(at, f.bytes);
    at += f.bytes;
    if (std::exchange(first, false)) {
      // The encoder's own frame: no sound, but how much silence is around it.
      const size_t tag = 4 + size_t(f.first_version ? f.channels == 1 ? 17 : 32 : f.channels == 1 ? 9 : 17);
      if (data.size() > tag + 4 && (std::memcmp(&data[tag], "Xing", 4) == 0 || std::memcmp(&data[tag], "Info", 4) == 0)) {
        if (data.size() >= tag + 144 && data[tag + 120] != 0) {
          skip += size_t(data[tag + 141] << 4 | data[tag + 142] >> 4);
          pad = size_t((data[tag + 142] & 0x0F) << 8 | data[tag + 143]);
        }
        continue;
      }
    }
    const size_t before = sound.Length();
    if (!decoder.Decode(data, sound)) ++damaged;
    // Whatever happens to a frame, the next one is where it belongs.
    for (auto& channel : sound.channels) channel.resize(before + size_t(f.samples));
  }
  if (sound.Length() <= skip) return Failed("no sound that can be read in its audio file");
  if (damaged > 2) return Failed(std::to_string(damaged) + " damaged MP3 frames");
  const size_t length = sound.Length() - skip;
  Cut(sound, skip, pad > kDecoderDelay ? length - std::min(length, pad - kDecoderDelay) : length);
  return sound;
}

}  // namespace

Sound Read(std::span<const uint8_t> file) {
  if (file.size() > 64 && std::memcmp(file.data(), "OggS", 4) == 0) {
    const size_t head = 27 + size_t(file[26]);
    if (head + 8 < file.size() && std::memcmp(file.data() + head, "OpusHead", 8) == 0) return ReadOpus(file);
    return ReadVorbis(file);
  }
  return ReadMp3(file);
}

Sound At(const Sound& sound, int rate) {
  if (sound.rate == rate || sound.Length() == 0) return sound;
  const int count = int(sound.channels.size());
  if (count > 2) return Failed("too many channels to resample");
  const int64_t layout = av_get_default_channel_layout(count);
  SwrContext* swr = swr_alloc_set_opts(nullptr, layout, AV_SAMPLE_FMT_FLTP, rate, layout, AV_SAMPLE_FMT_FLTP, sound.rate, 0, nullptr);
  if (!swr) return Failed("the resampler did not start");
  av_opt_set_int(swr, "filter_size", 64, 0);
  av_opt_set_double(swr, "cutoff", 0.97, 0);
  Sound out;
  if (swr_init(swr) < 0) {
    out.error = "the resampler did not start";
  } else {
    const size_t wanted = size_t((uint64_t(sound.Length()) * uint64_t(rate) + uint64_t(sound.rate) / 2) / uint64_t(sound.rate));
    out.rate = rate;
    out.channels.assign(size_t(count), std::vector<float>(wanted + 4096));
    size_t done = 0, taken = 0;
    while (done < wanted) {
      const int n = int(std::min<size_t>(65536, sound.Length() - taken));
      const uint8_t* from[2] = {};
      uint8_t* to[2] = {};
      for (int c = 0; c < count; ++c) {
        from[c] = reinterpret_cast<const uint8_t*>(sound.channels[size_t(c)].data() + taken);
        to[c] = reinterpret_cast<uint8_t*>(out.channels[size_t(c)].data() + done);
      }
      // A piece at a time: at a hundred minutes it gives nothing but silence.
      const int room = int(std::min<size_t>(1 << 17, wanted + 4096 - done));
      const int got = swr_convert(swr, to, room, n ? from : nullptr, n);
      if (got < 0 || (got == 0 && n == 0)) break;
      done += size_t(got);
      taken += size_t(n);
    }
    for (auto& channel : out.channels) channel.resize(wanted);
  }
  swr_free(&swr);
  return out;
}

void Mix(Sound& into, const Sound& other) {
  if (into.channels.empty()) {
    into.rate = other.rate;
    into.channels.resize(2);
  }
  for (size_t c = 0; c < 2; ++c) {
    const auto& from = other.channels[std::min(c, other.channels.size() - 1)];
    auto& to = into.channels[c];
    if (to.size() < from.size()) to.resize(from.size());
    for (size_t i = 0; i < from.size(); ++i) to[i] += from[i];
  }
  const size_t length = std::max(into.channels[0].size(), into.channels[1].size());
  for (auto& channel : into.channels) channel.resize(length);
}

std::vector<uint8_t> Write(const Sound& sound, float quality) {
  std::vector<uint8_t> out;
  vorbis_info info;
  vorbis_info_init(&info);
  int off = 0;
  if (vorbis_encode_setup_vbr(&info, long(sound.channels.size()), sound.rate, quality) != 0 ||
      (sound.channels.size() > 2 && vorbis_encode_ctl(&info, OV_ECTL_COUPLING_SET, &off) != 0) ||
      vorbis_encode_setup_init(&info) != 0) {
    vorbis_info_clear(&info);
    return out;
  }
  vorbis_comment comment;
  vorbis_comment_init(&comment);
  vorbis_dsp_state state;
  vorbis_analysis_init(&state, &info);
  vorbis_block block;
  vorbis_block_init(&state, &block);
  ogg_stream_state stream;
  ogg_stream_init(&stream, 1);
  ogg_page page;
  const auto put = [&] {
    out.insert(out.end(), page.header, page.header + page.header_len);
    out.insert(out.end(), page.body, page.body + page.body_len);
  };
  ogg_packet heads[3];
  vorbis_analysis_headerout(&state, &comment, &heads[0], &heads[1], &heads[2]);
  for (ogg_packet& head : heads) ogg_stream_packetin(&stream, &head);
  while (ogg_stream_flush(&stream, &page)) put();
  for (size_t at = 0; at <= sound.Length();) {
    const size_t n = std::min<size_t>(4096, sound.Length() - at);
    if (n) {
      float** to = vorbis_analysis_buffer(&state, int(n));
      for (size_t c = 0; c < sound.channels.size(); ++c) std::copy_n(sound.channels[c].data() + at, n, to[c]);
    }
    vorbis_analysis_wrote(&state, int(n));  // 0: the end
    while (vorbis_analysis_blockout(&state, &block) == 1) {
      vorbis_analysis(&block, nullptr);
      vorbis_bitrate_addblock(&block);
      ogg_packet packet;
      while (vorbis_bitrate_flushpacket(&state, &packet)) {
        ogg_stream_packetin(&stream, &packet);
        while (ogg_stream_pageout(&stream, &page)) put();
      }
    }
    if (n == 0) break;
    at += n;
  }
  while (ogg_stream_flush(&stream, &page)) put();
  ogg_stream_clear(&stream);
  vorbis_block_clear(&block);
  vorbis_dsp_clear(&state);
  vorbis_comment_clear(&comment);
  vorbis_info_clear(&info);
  return out;
}

double Amplify(std::vector<uint8_t>& vorbis, double db) {
  // The third packet has the codebooks: where each of its bytes is in the file, and its pages.
  std::vector<size_t> at, pages;
  int packet = 0;
  for (size_t page = 0; packet < 3;) {
    if (page + 27 > vorbis.size() || std::memcmp(&vorbis[page], "OggS", 4) != 0) return 0;
    const size_t segments = vorbis[page + 26];
    size_t body = page + 27 + segments;
    if (body > vorbis.size()) return 0;
    pages.push_back(page);
    for (size_t i = 0; i < segments && packet < 3; ++i) {
      const size_t n = vorbis[page + 27 + i];
      if (body + n > vorbis.size()) return 0;
      for (size_t k = 0; packet == 2 && k < n; ++k) at.push_back(body + k);
      body += n;
      if (n < 255) ++packet;
    }
    size_t end = page + 27 + segments;
    for (size_t i = 0; i < segments; ++i) end += vorbis[page + 27 + i];
    page = end;
  }
  std::vector<uint8_t> out = vorbis;
  size_t bit = 0;
  bool good = true;
  const auto get = [&](int bits) {
    uint32_t v = 0;
    for (int i = 0; i < bits; ++i, ++bit) {
      if (bit / 8 >= at.size()) {
        good = false;
        return 0u;
      }
      v |= uint32_t(vorbis[at[bit / 8]] >> (bit % 8) & 1) << i;
    }
    return v;
  };
  // Whole 256ths, which the numbers' 21 bits hold exactly: silence stays silence.
  const uint64_t times = uint64_t(std::lround(256 * std::pow(10.0, db / 20)));
  if (times == 0 || times > 1 << 16) return 0;
  const auto scale = [&] {
    const uint32_t old = get(32);
    uint64_t mantissa = (old & 0x1fffff) * times;
    int exponent = int(old >> 21 & 0x3ff) - 8;
    if (mantissa == 0) return;
    for (; mantissa >= 1 << 21; ++exponent) mantissa >>= 1;
    for (; mantissa < 1 << 20; --exponent) mantissa <<= 1;
    if (exponent < 0 || exponent > 1023) good = false;
    const uint32_t v = (old & 0x80000000) | uint32_t(exponent) << 21 | uint32_t(mantissa);
    for (int i = 0; good && i < 32; ++i) {
      const size_t b = bit - 32 + size_t(i);
      uint8_t& byte = out[at[b / 8]];
      byte = uint8_t((byte & ~(1 << (b % 8))) | (v >> i & 1) << (b % 8));
    }
  };
  if (get(8) != 5) return 0;
  for (const char c : std::string_view("vorbis")) {
    if (get(8) != uint8_t(c)) return 0;
  }
  for (uint32_t books = get(8) + 1; books && good; --books) {
    if (get(24) != 0x564342) return 0;
    const uint32_t dimensions = get(16), entries = get(24);
    if (get(1)) {  // lengths in order
      get(5);
      for (uint32_t have = 0; have < entries && good;) have += get(std::bit_width(entries - have));
    } else {
      const bool sparse = get(1) != 0;
      for (uint32_t i = 0; i < entries && good; ++i) {
        if (!sparse || get(1)) get(5);
      }
    }
    const uint32_t kind = get(4);
    if (kind > 2 || dimensions == 0) return 0;
    if (kind == 0) continue;
    scale();
    scale();
    const uint32_t bits = get(4) + 1;
    get(1);
    uint64_t values = uint64_t(entries) * dimensions;
    if (kind == 1) {  // the greatest whole number whose power of `dimensions` is no more than `entries`
      const auto fits = [&](uint64_t v) {
        uint64_t power = 1;
        for (uint32_t i = 0; i < dimensions && power <= entries; ++i) power *= v;
        return power <= entries;
      };
      for (values = 1; values < entries && fits(values + 1);) ++values;
    }
    bit += values * bits;
  }
  if (!good || bit / 8 >= at.size()) return 0;
  for (const size_t start : pages) {
    ogg_page page;
    page.header = &out[start];
    page.header_len = 27 + out[start + 26];
    page.body = page.header + page.header_len;
    page.body_len = 0;
    for (int i = 0; i < out[start + 26]; ++i) page.body_len += out[start + 27 + size_t(i)];
    ogg_page_checksum_set(&page);
  }
  vorbis = std::move(out);
  return 20 * std::log10(double(times) / 256);
}

float Peak(const Sound& sound) {
  float peak = 0;
  for (const auto& channel : sound.channels) {
    for (const float v : channel) peak = std::max(peak, std::abs(v));
  }
  return peak;
}

double Loudness(const Sound& sound) {
  if (sound.Length() == 0) return -70;
  // The two filters of the standard for any rate, by the bilinear transform.
  const auto filter = [&](double f, double q, double gain, bool shelf) {
    const double k = std::tan(std::numbers::pi * f / sound.rate), a0 = 1 + k / q + k * k;
    std::array<double, 5> c{1, -2, 1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0};
    if (shelf) {
      const double vh = std::pow(10, gain / 20), vb = std::pow(vh, 0.4996667741545416);
      c[0] = (vh + vb * k / q + k * k) / a0, c[1] = 2 * (k * k - vh) / a0, c[2] = (vh - vb * k / q + k * k) / a0;
    }
    return c;
  };
  const auto high = filter(1681.974450955533, 0.7071752369554196, 3.999843853973347, true);
  const auto low = filter(38.13547087602444, 0.5003270373238773, 0, false);
  const size_t step = size_t(sound.rate) / 10, steps = sound.Length() / step;
  std::vector<double> energy(steps);  // of each tenth of a second
  for (const auto& channel : sound.channels) {
    double a1 = 0, a2 = 0, b1 = 0, b2 = 0;
    for (size_t i = 0; i < steps * step; ++i) {
      const double x = channel[i], y = high[0] * x + a1;
      a1 = high[1] * x - high[3] * y + a2;
      a2 = high[2] * x - high[4] * y;
      const double z = low[0] * y + b1;
      b1 = low[1] * y - low[3] * z + b2;
      b2 = low[2] * y - low[4] * z;
      energy[i / step] += z * z;
    }
  }
  std::vector<double> blocks;
  for (size_t i = 0; i + 4 <= steps; ++i) blocks.push_back((energy[i] + energy[i + 1] + energy[i + 2] + energy[i + 3]) / double(4 * step));
  const auto mean = [&](double above) {
    double sum = 0;
    size_t n = 0;
    for (const double b : blocks) {
      if (b > above) sum += b, ++n;
    }
    return n ? sum / double(n) : 0;
  };
  const double floor = std::pow(10, (-70 + 0.691) / 10), first = mean(floor);
  const double all = first > 0 ? mean(std::max(floor, first / 10)) : 0;
  return all > 0 ? -0.691 + 10 * std::log10(all) : -70;
}

}  // namespace rb2::audio
