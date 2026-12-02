// SPDX-License-Identifier: AGPL-3.0-only
#include "media/stream.h"
#include "media/hevc.h"
#include "core/log.h"
#include "core/util.h"
#include "platform/ndl.h"
#include "platform/pad.h"

#include <chiaki/opusdecoder.h>
#include <chiaki/session.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#define STREAM_NICE (-10) // above the UI and other apps; real-time classes are not allowed to apps
#define HEVC_KEEP_REFS 2 // reference pictures left in each HEVC frame's list (media/hevc.h)
#define HEVC_SLACK 128      // room hevc_trim_refs asks for beyond the frame
#define VQ_SLOTS 8 // a decoder this far behind gets a fresh keyframe instead
#define AUDIO_RING (48000 * 2 * 2) // one second of 48 kHz stereo S16
#define AUDIO_MAX_LATENCY (48000 * 2 * 2 * 6 / 100) // drop audio queued beyond 60 ms (NDL holds ~80 ms more)

typedef struct
{
	uint8_t *buf;
	size_t len, cap;
	uint64_t arrived; // now_us() when chiaki delivered it
} VFrame;

static struct
{
	bool active;
	ChiakiSession session;
	ChiakiOpusDecoder opus;
	char host[48];

	bool stopping;

	// events
	bool connected, quit, pin_requested, pin_incorrect;
	int quit_reason;
	char quit_text[128];

	// video queue to the decoder
	bool hevc;
	HevcStream hevc_stream;
	VFrame vq[VQ_SLOTS];
	int vhead, vcount;
	pthread_t video_thread;

	// audio ring
	uint8_t *ring;
	size_t rhead, rcount;
	pthread_t audio_thread;

	// haptics / rumble
	uint8_t rumble_strong, rumble_weak, haptic_strong, haptic_weak;
	uint64_t haptic_at;
	bool haptics;

	// stats: counters are atomic, so the hot path never takes a lock for them
	uint64_t stat_at;
	uint32_t frames, bytes;
	uint32_t frames_lost, idr_requests, held_us, held_max_us;
	StreamStats stats;
} S;

// Static so other threads may always lock them, even while a session is torn down.
// Video and audio have their own lock and condition: a packet of one never wakes
// or delays the other's thread. g_lock guards the session's events and lifetime.
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_vlock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_vcond = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t g_alock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_acond = PTHREAD_COND_INITIALIZER;

#define COUNT(field, n) __atomic_add_fetch(&S.field, (n), __ATOMIC_RELAXED)

static void update_rumble(void)
{
	uint8_t strong = S.rumble_strong > S.haptic_strong ? S.rumble_strong : S.haptic_strong;
	uint8_t weak = S.rumble_weak > S.haptic_weak ? S.rumble_weak : S.haptic_weak;
	pad_rumble(strong, weak);
}

static void event_cb(ChiakiEvent *event, void *user)
{
	(void)user;
	switch(event->type)
	{
		case CHIAKI_EVENT_CONNECTED:
		{
			// Takion's default receive buffer is small for 1080p at high bitrates.
			int size = 1 << 20;
			setsockopt(S.session.stream_connection.takion.sock, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
			pthread_mutex_lock(&g_lock);
			S.connected = true;
			pthread_mutex_unlock(&g_lock);
			log_msg("stream: connected");
			break;
		}
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
			pthread_mutex_lock(&g_lock);
			S.pin_requested = true;
			S.pin_incorrect = event->login_pin_request.pin_incorrect;
			pthread_mutex_unlock(&g_lock);
			break;
		case CHIAKI_EVENT_RUMBLE:
			S.rumble_strong = event->rumble.left;
			S.rumble_weak = event->rumble.right;
			update_rumble();
			break;
		case CHIAKI_EVENT_QUIT:
			pthread_mutex_lock(&g_lock);
			S.quit = true;
			S.quit_reason = event->quit.reason;
			snprintf(S.quit_text, sizeof(S.quit_text), "%s",
			         event->quit.reason_str ? event->quit.reason_str : chiaki_quit_reason_string(event->quit.reason));
			pthread_mutex_unlock(&g_lock);
			log_msg("stream: quit (%s)", chiaki_quit_reason_string(event->quit.reason));
			break;
		case CHIAKI_EVENT_VIDEO_FEC_FAILURE:
			if(event->video_fec_failure.idr_request_sent)
				COUNT(idr_requests, 1);
			break;
		default:
			break;
	}
}

// chiaki's receive thread: copy the frame and return at once.
static bool video_cb(uint8_t *buf, size_t size, int32_t frames_lost, bool frame_recovered, void *user)
{
	(void)user;
	(void)frame_recovered;
	uint64_t arrived = now_us();
	if(frames_lost > 0)
		COUNT(frames_lost, (uint32_t)frames_lost);
	if(S.hevc && hevc_is_parameters(buf, size))
	{
		hevc_stream_init(&S.hevc_stream, buf, size);
		log_msg("stream: HEVC reference lists %s", S.hevc_stream.ok ? "are cut for the TV's decoder" : "not understood: frames pass unchanged");
	}
	pthread_mutex_lock(&g_vlock);
	if(S.vcount == VQ_SLOTS)
	{
		// The decoder fell behind: drop the backlog and ask for a new keyframe.
		S.vcount = 0;
		pthread_mutex_unlock(&g_vlock);
		COUNT(idr_requests, 1);
		return false;
	}
	// The tail slot is this thread's alone until it is published: the consumer only
	// takes from the head, and a pop leaves (head + count) unchanged. So the copy,
	// the slow part, runs without the lock.
	VFrame *f = &S.vq[(S.vhead + S.vcount) % VQ_SLOTS];
	pthread_mutex_unlock(&g_vlock);
	if(f->cap < size + HEVC_SLACK)
	{
		size_t cap = (size + HEVC_SLACK) * 3 / 2;
		uint8_t *nb = realloc(f->buf, cap);
		if(!nb)
			return false;
		f->buf = nb;
		f->cap = cap;
	}
	// The PS5's HEVC frames list every picture it holds; LG's decoder stops showing
	// pictures when that list is long, so it is cut to what the frame uses (media/hevc.h).
	bool missing = false;
	size_t cut = S.hevc ? hevc_trim_refs(&S.hevc_stream, buf, size, f->buf, f->cap, HEVC_KEEP_REFS, &missing) : 0;
	if(missing)
	{
		// The PS5 went back to a picture the decoder was told to release: start afresh.
		COUNT(idr_requests, 1);
		return false;
	}
	if(!cut)
		memcpy(f->buf, buf, size);
	f->len = cut ? cut : size;
	f->arrived = arrived;
	pthread_mutex_lock(&g_vlock);
	S.vcount++;
	pthread_cond_signal(&g_vcond);
	pthread_mutex_unlock(&g_vlock);
	COUNT(bytes, (uint32_t)size);
	return true;
}

static void *video_thread(void *arg)
{
	(void)arg;
	VFrame work = { 0 };
	pthread_mutex_lock(&g_vlock);
	while(!S.stopping)
	{
		if(!S.vcount)
		{
			pthread_cond_wait(&g_vcond, &g_vlock);
			continue;
		}
		// Swap buffers with the queue slot: no second copy of the frame.
		VFrame *slot = &S.vq[S.vhead];
		VFrame frame = *slot;
		*slot = work;
		work = frame;
		S.vhead = (S.vhead + 1) % VQ_SLOTS;
		S.vcount--;
		pthread_mutex_unlock(&g_vlock);
		ndl_video(work.buf, work.len);
		// How long the frame was in this app: from the network to the TV's decoder.
		uint32_t held = (uint32_t)(now_us() - work.arrived);
		COUNT(frames, 1);
		COUNT(held_us, held);
		if(held > __atomic_load_n(&S.held_max_us, __ATOMIC_RELAXED))
			__atomic_store_n(&S.held_max_us, held, __ATOMIC_RELAXED);
		pthread_mutex_lock(&g_vlock);
	}
	pthread_mutex_unlock(&g_vlock);
	free(work.buf);
	return NULL;
}

static void opus_settings_cb(uint32_t channels, uint32_t rate, void *user)
{
	(void)user;
	log_msg("stream: audio %u ch %u Hz", channels, rate);
}

static void opus_frame_cb(int16_t *buf, size_t samples, void *user)
{
	(void)user;
	size_t bytes = samples * 2 * sizeof(int16_t);
	pthread_mutex_lock(&g_alock);
	if(S.rcount + bytes > AUDIO_MAX_LATENCY)
	{
		// Keep latency bounded: drop the oldest audio.
		size_t drop = S.rcount + bytes - AUDIO_MAX_LATENCY;
		drop -= drop % 4;
		S.rhead = (S.rhead + drop) % AUDIO_RING;
		S.rcount -= drop;
	}
	size_t tail = (S.rhead + S.rcount) % AUDIO_RING;
	const uint8_t *src = (const uint8_t *)buf;
	size_t first = bytes < AUDIO_RING - tail ? bytes : AUDIO_RING - tail;
	memcpy(S.ring + tail, src, first);
	memcpy(S.ring, src + first, bytes - first);
	S.rcount += bytes;
	pthread_cond_signal(&g_acond);
	pthread_mutex_unlock(&g_alock);
}

static void *audio_thread(void *arg)
{
	(void)arg;
	const size_t chunk = 480 * 4; // 10 ms
	uint8_t buf[480 * 4 * 4];
	pthread_mutex_lock(&g_alock);
	while(!S.stopping)
	{
		// Haptics stop when their frames do.
		if(S.haptic_at && now_ms() - S.haptic_at > 120)
		{
			S.haptic_at = 0;
			S.haptic_strong = S.haptic_weak = 0;
			update_rumble();
		}
		if(S.rcount < chunk)
		{
			struct timespec ts;
			clock_gettime(CLOCK_REALTIME, &ts);
			ts.tv_nsec += 50 * 1000000;
			if(ts.tv_nsec >= 1000000000)
				ts.tv_sec++, ts.tv_nsec -= 1000000000;
			pthread_cond_timedwait(&g_acond, &g_alock, &ts);
			continue;
		}
		size_t n = S.rcount < sizeof(buf) ? S.rcount : sizeof(buf);
		n -= n % 4;
		size_t first = n < AUDIO_RING - S.rhead ? n : AUDIO_RING - S.rhead;
		memcpy(buf, S.ring + S.rhead, first);
		memcpy(buf + first, S.ring, n - first);
		S.rhead = (S.rhead + n) % AUDIO_RING;
		S.rcount -= n;
		pthread_mutex_unlock(&g_alock);
		ndl_audio((const int16_t *)buf, n); // blocks while NDL's buffer is full: that paces this thread
		pthread_mutex_lock(&g_alock);
	}
	pthread_mutex_unlock(&g_alock);
	return NULL;
}

// The console's haptics are 3 kHz stereo PCM for the DualSense's actuators; over
// Bluetooth the TV only offers rumble motors, so play their loudness as rumble.
static void haptics_header_cb(ChiakiAudioHeader *header, void *user) { (void)header; (void)user; }

static void haptics_frame_cb(uint8_t *buf, size_t size, void *user)
{
	(void)user;
	if(!S.haptics || size < 4)
		return;
	size_t n = size / 4;
	uint32_t suml = 0, sumr = 0;
	for(size_t i = 0; i < n; i++)
	{
		int16_t l, r;
		memcpy(&l, buf + i * 4, 2);
		memcpy(&r, buf + i * 4 + 2, 2);
		suml += (uint32_t)(l < 0 ? -l : l);
		sumr += (uint32_t)(r < 0 ? -r : r);
	}
	uint32_t al = suml / n, ar = sumr / n;
	// ~4000 average amplitude is a strong effect
	// 16 levels: small changes in loudness do not each cost a Bluetooth report.
	uint32_t strong = al * 255 / 4000, weak = ar * 255 / 4000;
	S.haptic_strong = (uint8_t)(strong > 255 ? 255 : strong) & 0xf0;
	S.haptic_weak = (uint8_t)(weak > 255 ? 255 : weak) & 0xf0;
	S.haptic_at = now_ms();
	update_rumble();
}

// The controller's state and the TV remote's buttons, merged.
static pthread_mutex_t g_ctrl_lock = PTHREAD_MUTEX_INITIALIZER;
static ChiakiControllerState g_pad_state;
static uint32_t g_remote_buttons;

static void send_controller(void)
{
	ChiakiControllerState s = g_pad_state;
	s.buttons |= g_remote_buttons;
	chiaki_session_set_controller_state(&S.session, &s);
}

static void pad_cb(const ChiakiControllerState *state, void *user)
{
	(void)user;
	pthread_mutex_lock(&g_ctrl_lock);
	g_pad_state = *state;
	send_controller();
	pthread_mutex_unlock(&g_ctrl_lock);
}

void stream_remote_buttons(uint32_t buttons)
{
	pthread_mutex_lock(&g_ctrl_lock);
	if(S.active && buttons != g_remote_buttons)
	{
		g_remote_buttons = buttons;
		send_controller();
	}
	pthread_mutex_unlock(&g_ctrl_lock);
}

bool stream_start(const char *host, const Registration *reg, const uint8_t account_id[8], const Settings *s, FlowErr *err)
{
	stream_stop();
	if(!ndl_available())
	{
		flow_err_set(err, "ndl", "This TV's video player (NDL DirectMedia) is not available, so the stream cannot be shown.");
		return false;
	}
	pthread_mutex_lock(&g_lock);
	memset(&S, 0, sizeof(S));
	pthread_mutex_unlock(&g_lock);
	STRSET(S.host, host);
	S.haptics = s->haptics;
	S.hevc = s->codec == CODEC_HEVC;
	S.ring = malloc(AUDIO_RING);
	if(!S.ring)
	{
		flow_err_set(err, "engine", "The TV is out of memory. Close other apps and try again.");
		return false;
	}

	ChiakiConnectInfo ci;
	memset(&ci, 0, sizeof(ci));
	ci.ps5 = true;
	ci.host = S.host;
	memcpy(ci.regist_key, reg->regist_key, sizeof(ci.regist_key));
	memcpy(ci.morning, reg->morning, sizeof(ci.morning));
	ChiakiVideoResolutionPreset preset = s->resolution == 360 ? CHIAKI_VIDEO_RESOLUTION_PRESET_360p
	                                     : s->resolution == 540 ? CHIAKI_VIDEO_RESOLUTION_PRESET_540p
	                                     : s->resolution == 720 ? CHIAKI_VIDEO_RESOLUTION_PRESET_720p
	                                                            : CHIAKI_VIDEO_RESOLUTION_PRESET_1080p;
	chiaki_connect_video_profile_preset(&ci.video_profile, preset,
	                                    s->fps == 30 ? CHIAKI_VIDEO_FPS_PRESET_30 : CHIAKI_VIDEO_FPS_PRESET_60);
	ci.video_profile.bitrate = (unsigned)s->bitrate;
	ci.video_profile.codec = s->codec == CODEC_HEVC ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264;
	ci.video_profile_auto_downgrade = true;
	ci.enable_keyboard = false;
	ci.enable_dualsense = true;
	ci.auto_regist = false;
	memcpy(ci.psn_account_id, account_id, CHIAKI_PSN_ACCOUNT_ID_SIZE);
	ci.packet_loss_max = 0.05;
	ci.enable_idr_on_fec_failure = true;

	if(!ndl_open((int)ci.video_profile.width, (int)ci.video_profile.height, s->codec))
	{
		free(S.ring);
		flow_err_set(err, "ndl", "The TV could not open its video player for the stream. Close other video apps and try again.");
		return false;
	}
	S.stats.width = (int)ci.video_profile.width;
	S.stats.height = (int)ci.video_profile.height;
	S.stats.hevc = s->codec == CODEC_HEVC;

	ChiakiErrorCode e = chiaki_session_init(&S.session, &ci, log_chiaki());
	if(e != CHIAKI_ERR_SUCCESS)
	{
		ndl_close();
		free(S.ring);
		flow_err_set(err, "engine", "The streaming engine could not start a session.");
		log_msg("stream: session init failed: %s", chiaki_error_string(e));
		return false;
	}
	chiaki_session_set_event_cb(&S.session, event_cb, NULL);
	chiaki_session_set_video_sample_cb(&S.session, video_cb, NULL);
	chiaki_opus_decoder_init(&S.opus, log_chiaki());
	chiaki_opus_decoder_set_cb(&S.opus, opus_settings_cb, opus_frame_cb, NULL);
	ChiakiAudioSink sink;
	chiaki_opus_decoder_get_sink(&S.opus, &sink);
	chiaki_session_set_audio_sink(&S.session, &sink);
	ChiakiAudioSink haptics = { .user = NULL, .header_cb = haptics_header_cb, .frame_cb = haptics_frame_cb };
	chiaki_session_set_haptics_sink(&S.session, &haptics);

	// The media threads, and chiaki's network and input threads started below,
	// inherit this thread's priority: raise it while they are created.
	bool boosted = thread_priority(STREAM_NICE);
	pthread_create(&S.video_thread, NULL, video_thread, NULL);
	pthread_create(&S.audio_thread, NULL, audio_thread, NULL);
	pthread_mutex_lock(&g_lock);
	S.active = true;
	S.stat_at = now_ms();
	pthread_mutex_unlock(&g_lock);

	pthread_mutex_lock(&g_ctrl_lock);
	chiaki_controller_state_set_idle(&g_pad_state);
	g_remote_buttons = 0;
	pthread_mutex_unlock(&g_ctrl_lock);
	static const float scale[] = { 0.0f, 0.5f, 1.0f, 2.0f };
	pad_set_rumble_scale(scale[s->rumble]);
	pad_set_stream_cb(pad_cb, NULL, s->motion);

	e = chiaki_session_start(&S.session);
	thread_priority(0);
	log_msg("stream: thread priority %s", boosted ? "raised" : "not raised (refused)");
	if(e != CHIAKI_ERR_SUCCESS)
	{
		log_msg("stream: session start failed: %s", chiaki_error_string(e));
		stream_stop();
		flow_err_set(err, "engine", "The streaming engine could not connect to the PS5.");
		return false;
	}
	log_msg("stream: starting %ux%u@%u %s %u kbps", ci.video_profile.width, ci.video_profile.height,
	        ci.video_profile.max_fps, s->codec == CODEC_HEVC ? "HEVC" : "H.264", ci.video_profile.bitrate);
	return true;
}

bool stream_is_connected(void)
{
	if(!S.active)
		return false;
	pthread_mutex_lock(&g_lock);
	bool c = S.connected;
	pthread_mutex_unlock(&g_lock);
	return c;
}

bool stream_has_quit(int *reason, char *text, size_t text_size)
{
	if(!S.active)
		return true;
	pthread_mutex_lock(&g_lock);
	bool q = S.quit;
	if(q && reason)
		*reason = S.quit_reason;
	if(q && text)
		snprintf(text, text_size, "%s", S.quit_text);
	pthread_mutex_unlock(&g_lock);
	return q;
}

bool stream_login_pin_requested(bool *incorrect)
{
	if(!S.active)
		return false;
	pthread_mutex_lock(&g_lock);
	bool r = S.pin_requested;
	if(incorrect)
		*incorrect = S.pin_incorrect;
	pthread_mutex_unlock(&g_lock);
	return r;
}

void stream_set_login_pin(const char *pin)
{
	if(!S.active)
		return;
	pthread_mutex_lock(&g_lock);
	S.pin_requested = false;
	pthread_mutex_unlock(&g_lock);
	chiaki_session_set_login_pin(&S.session, (const uint8_t *)pin, strlen(pin));
}

void stream_stop(void)
{
	pthread_mutex_lock(&g_lock);
	bool active = S.active;
	S.active = false;
	pthread_mutex_unlock(&g_lock);
	if(!active)
		return;
	pad_set_stream_cb(NULL, NULL, false);
	pthread_mutex_lock(&g_ctrl_lock); // no remote key reaches a session being torn down
	pthread_mutex_unlock(&g_ctrl_lock);
	chiaki_session_stop(&S.session);
	chiaki_session_join(&S.session);
	pthread_mutex_lock(&g_vlock);
	pthread_mutex_lock(&g_alock);
	S.stopping = true;
	pthread_cond_broadcast(&g_vcond);
	pthread_cond_broadcast(&g_acond);
	pthread_mutex_unlock(&g_alock);
	pthread_mutex_unlock(&g_vlock);
	pthread_join(S.video_thread, NULL);
	pthread_join(S.audio_thread, NULL);
	chiaki_session_fini(&S.session);
	chiaki_opus_decoder_fini(&S.opus);
	ndl_close();
	pad_rumble(0, 0);
	for(int i = 0; i < VQ_SLOTS; i++)
		free(S.vq[i].buf);
	free(S.ring);
	S.ring = NULL;
	log_msg("stream: stopped");
}

void stream_stats(StreamStats *out)
{
	pthread_mutex_lock(&g_lock);
	if(!S.active)
	{
		pthread_mutex_unlock(&g_lock);
		memset(out, 0, sizeof(*out));
		return;
	}
	uint64_t now = now_ms();
	uint64_t dt = now - S.stat_at;
	if(dt >= 1000)
	{
		uint32_t frames = __atomic_exchange_n(&S.frames, 0, __ATOMIC_RELAXED);
		uint32_t bytes = __atomic_exchange_n(&S.bytes, 0, __ATOMIC_RELAXED);
		S.stats.fps = (float)frames * 1000.0f / (float)dt;
		S.stats.mbps = (float)bytes * 8.0f / 1000.0f / (float)dt;
		uint32_t held = __atomic_exchange_n(&S.held_us, 0, __ATOMIC_RELAXED);
		S.stats.held_ms = frames ? (float)held / (float)frames / 1000.0f : 0;
		S.stats.held_max_ms = (float)__atomic_exchange_n(&S.held_max_us, 0, __ATOMIC_RELAXED) / 1000.0f;
		S.stat_at = now;
	}
	S.stats.frames_lost = __atomic_load_n(&S.frames_lost, __ATOMIC_RELAXED);
	S.stats.idr_requests = __atomic_load_n(&S.idr_requests, __ATOMIC_RELAXED);
	S.stats.loss = (float)S.session.stream_connection.congestion_control.packet_loss;
	*out = S.stats;
	pthread_mutex_unlock(&g_lock);
	out->ndl_queue = ndl_video_queue();
}

void stream_press_ps(void)
{
	if(S.active)
		chiaki_session_go_home(&S.session);
}
