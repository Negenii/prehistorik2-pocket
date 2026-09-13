/*
 * of_mixer.c — audio mixing for the blues engine on openfpgaOS.
 *
 * This is upstream's mixer.c with libmodplug swapped out. The engine asks for
 * one sound channel at a time and mixes it itself into 16-bit mono at 22050
 * Hz; that arithmetic is unchanged. Music goes to libxmp instead: the game's
 * .TRK files turn out to be ordinary four-channel ProTracker modules once the
 * SQZ packing comes off, signature "M.K." and all.
 */

#include "mixer.h"
#include "sys.h"
#include "util.h"

#include "xmp.h"

struct mixerchannel_t {
	const uint8_t *data;
	uint32_t pos;
	uint32_t step;
	uint32_t size;
	mix_repeat_sound_cb repeat_cb;
};

static const int _rate = SYS_AUDIO_FREQ;
static struct mixerchannel_t _channel;
static xmp_context _xmp;
static int _xmp_playing;

static void mix(void *param, uint8_t *buf, int len) {
	if (_xmp_playing && xmp_play_buffer(_xmp, buf, len, 0) == 0) {
		/* Music fills the buffer; sound effects mix on top of it below. */
	} else {
		memset(buf, 0, len);
	}
	if (!_channel.data) {
		return;
	}
	for (int i = 0; i < len; i += sizeof(int16_t)) {
		uint32_t pos = _channel.pos >> 16;
		if (pos >= _channel.size) {
			_channel.data = 0;
			if (_channel.repeat_cb) {
				_channel.repeat_cb(&_channel.data, &_channel.size);
			}
			if (!_channel.data) {
				break;
			}
			_channel.pos = 0;
			pos = 0;
		}
		/* Samples are signed 8-bit; the shift up to 16-bit is upstream's. */
		const int sample = *(int16_t *)(buf + i) + ((int8_t)_channel.data[pos]) * 256;
		*(int16_t *)(buf + i) = (sample < -32768 ? -32768 : (sample > 32767 ? 32767 : sample));
		_channel.pos += _channel.step;
	}
}

static void mixer_init(void) {
	_xmp = xmp_create_context();
	g_sys.start_audio(mix, 0);
}

static void mixer_fini(void) {
	g_sys.stop_audio();
	if (_xmp) {
		if (_xmp_playing) {
			xmp_end_player(_xmp);
			xmp_release_module(_xmp);
		}
		xmp_free_context(_xmp);
		_xmp = 0;
	}
}

static void play_sound(const uint8_t *data, uint32_t size, int freq, mix_repeat_sound_cb repeat_cb) {
	g_sys.lock_audio();
	_channel.data = data;
	_channel.pos = 0;
	_channel.step = (freq << 16) / _rate;
	_channel.size = size;
	_channel.repeat_cb = repeat_cb;
	g_sys.unlock_audio();
}

static void play_music(const uint8_t *data, uint32_t size) {
	if (!_xmp) {
		return;
	}
	g_sys.lock_audio();
	if (_xmp_playing) {
		xmp_end_player(_xmp);
		xmp_release_module(_xmp);
		_xmp_playing = 0;
	}
	/* libxmp copies what it needs, so the engine is free to release the
	 * module the moment this returns, which is exactly what it does. */
	if (xmp_load_module_from_memory(_xmp, data, (long)size) == 0) {
		if (xmp_start_player(_xmp, _rate, XMP_FORMAT_MONO) == 0) {
			_xmp_playing = 1;
		} else {
			xmp_release_module(_xmp);
		}
	}
	g_sys.unlock_audio();
}

struct mixer_t g_mix = {
	.init = mixer_init,
	.fini = mixer_fini,
	.play_sound = play_sound,
	.play_music = play_music,
};
