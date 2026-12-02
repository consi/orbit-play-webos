// SPDX-License-Identifier: AGPL-3.0-only
#include "platform/ndl.h"
#include "core/log.h"

#define NDL_DIRECTMEDIA_API_VERSION 2
#include <NDL_directmedia_types.h>

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#define NDL_LIBRARY "libNDL_directmedia.so.1"

static struct
{
	bool tried, ok;
	int (*init)(const char *app_id, ResourceReleased cb);
	int (*quit)(void);
	const char *(*error)(void);
	int (*load)(NDL_DIRECTMEDIA_DATA_INFO_T *info, NDLMediaLoadCallback cb);
	int (*unload)(void);
	int (*video_play)(void *buf, unsigned int size, long long pts);
	int (*audio_play)(void *buf, unsigned int size, long long pts);
	int (*render_len)(int *n);
	int (*set_app_state)(NDL_DIRECTMEDIA_APP_STATE state);
} api;

static struct
{
	bool initialized, loaded;
	uint64_t loaded_ms;
	bool video_err, audio_err;
} g;

static bool load_api(void)
{
	if(api.tried)
		return api.ok;
	api.tried = true;
	void *lib = dlopen(NDL_LIBRARY, RTLD_NOW | RTLD_LOCAL);
	if(!lib)
	{
		log_msg("ndl: %s: %s", NDL_LIBRARY, dlerror());
		return false;
	}
#define SYM(field, name, required)                                                                                     \
	do                                                                                                                 \
	{                                                                                                                  \
		*(void **)&api.field = dlsym(lib, name);                                                                       \
		if(required && !api.field)                                                                                     \
		{                                                                                                              \
			log_msg("ndl: missing %s", name);                                                                          \
			return false;                                                                                              \
		}                                                                                                              \
	} while(0)
	SYM(init, "NDL_DirectMediaInit", true);
	SYM(quit, "NDL_DirectMediaQuit", true);
	SYM(error, "NDL_DirectMediaGetError", true);
	SYM(load, "NDL_DirectMediaLoad", true);
	SYM(unload, "NDL_DirectMediaUnload", true);
	SYM(video_play, "NDL_DirectVideoPlay", true);
	SYM(audio_play, "NDL_DirectAudioPlay", true);
	SYM(render_len, "NDL_DirectVideoGetRenderBufferLength", false);
	SYM(set_app_state, "NDL_DirectMediaSetAppState", false);
#undef SYM
	api.ok = true;
	return true;
}

bool ndl_available(void) { return load_api(); }

static void load_cb(int type, long long num, const char *str)
{
	log_msg("ndl: event 0x%02x %lld %s", type, num, str ? str : "");
}

bool ndl_open(int width, int height, Codec codec)
{
	if(g.loaded)
		return true;
	if(!load_api())
		return false;
	if(!g.initialized)
	{
		const char *appid = getenv("APPID");
		if(!appid || !*appid)
			appid = ORBIT_APP_ID;
		if(api.init(appid, NULL) != 0)
		{
			log_msg("ndl: DirectMediaInit failed: %s", api.error());
			return false;
		}
		g.initialized = true;
	}
	NDL_DIRECTMEDIA_DATA_INFO_T info;
	memset(&info, 0, sizeof(info));
	info.video.width = width;
	info.video.height = height;
	info.video.type = codec == CODEC_HEVC ? NDL_VIDEO_TYPE_H265 : NDL_VIDEO_TYPE_H264;
	info.audio.pcm.type = NDL_AUDIO_TYPE_PCM;
	info.audio.pcm.format = NDL_DIRECTMEDIA_AUDIO_PCM_FORMAT_S16LE;
	info.audio.pcm.channelMode = NDL_DIRECTMEDIA_AUDIO_PCM_MODE_STEREO;
	info.audio.pcm.sampleRate = NDL_DIRECTMEDIA_AUDIO_PCM_SAMPLE_RATE_48KHZ;
	if(api.load(&info, load_cb) != 0)
	{
		log_msg("ndl: DirectMediaLoad failed: %s", api.error());
		return false;
	}
	g.loaded = true;
	g.loaded_ms = now_ms();
	g.video_err = g.audio_err = false;
	log_msg("ndl: loaded %dx%d %s + PCM 48 kHz stereo", width, height, codec == CODEC_HEVC ? "HEVC" : "H.264");
	return true;
}

void ndl_close(void)
{
	if(g.loaded)
	{
		api.unload();
		g.loaded = false;
	}
	if(g.initialized)
	{
		api.quit();
		g.initialized = false;
	}
}

bool ndl_video(const uint8_t *data, size_t len)
{
	if(!g.loaded)
		return false;
	if(api.video_play((void *)data, (unsigned)len, (long long)(now_ms() - g.loaded_ms)) != 0)
	{
		if(!g.video_err)
			log_msg("ndl: DirectVideoPlay failed: %s", api.error());
		g.video_err = true;
		return false;
	}
	return true;
}

bool ndl_audio(const int16_t *pcm, size_t bytes)
{
	if(!g.loaded)
		return false;
	if(api.audio_play((void *)pcm, (unsigned)bytes, (long long)(now_ms() - g.loaded_ms)) != 0)
	{
		if(!g.audio_err)
			log_msg("ndl: DirectAudioPlay failed: %s", api.error());
		g.audio_err = true;
		return false;
	}
	return true;
}

int ndl_video_queue(void)
{
	int n = -1;
	if(g.loaded && api.render_len && api.render_len(&n) != 0)
		n = -1;
	return n;
}

void ndl_set_app_state(bool foreground)
{
	if(g.initialized && api.set_app_state)
		api.set_app_state(foreground ? NDL_DIRECTMEDIA_APP_STATE_FOREGROUND : NDL_DIRECTMEDIA_APP_STATE_BACKGROUND);
}
