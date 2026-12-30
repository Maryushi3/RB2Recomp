/* FFmpeg's reader of Opus's bands, which the SDK's settings for FFmpeg (no Opus in the game) make give nothing but silence. */

#include "config.h"
#undef CONFIG_OPUS_DECODER
#define CONFIG_OPUS_DECODER 1

#include "libavcodec/opus_pvq.c"
