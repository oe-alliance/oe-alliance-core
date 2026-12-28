/*
 * dreamaudiod - audio decoding service for the allwinnersd image
 *
 * The SoC has no audio decoder. The kernel offers one per audio decoder of
 * the DVB API (/dev/dvb/adapter0/dreamaudio0): the player drives it like any
 * audio decoder and its demux filters deliver the transport stream there.
 * This service reads the stream, decodes it and writes it with its PTS to
 * the I2S output of HDMI, whose PCM (sunxi-avsync) paces the output by the
 * DVB system time clock.
 *
 * A copy of the dreamaudiod of the WeTek Play2 (meta-wetek). The Allwinner
 * SoCs have one I2S output to HDMI and no S/PDIF FIFO. Their HDMI takes a
 * bitstream only as IEC 958 subframes: the output packs the IEC 61937
 * words of the spdif muxer into them (preamble, channel status, parity),
 * sun4i-i2s moves the bits to where dw-hdmi expects them.
 *
 * Based on the dreamaudiod of the GTMedia GTX; the platform parts (HDMI
 * sink, output routing, system clock) use the mainline interfaces: the
 * EDID of the DRM connector, the IEC958 controls and DMX_GET_STC.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <ctime>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>
#include <vector>

#include <dirent.h>

#include <alsa/asoundlib.h>
#include <linux/dvb/audio.h>
#include <linux/dvb/dmx.h>
#include <neaacdec.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include "dreamaudio.h"

#define TS_SIZE 188
/* raw PCM of dvbaudiosink, the AUDIOTYPE_RAW of a build without DREAMBOX */
#define BYPASS_RAW 0x30
/* DVD LPCM of dvbaudiosink (AUDIOTYPE_LPCM): each PES keeps the private
 * stream 1 header, sub-stream id 0xa0-0xaf, frame count, first access unit
 * and the three bytes of the format, then the big-endian samples */
#define BYPASS_LPCM 6
#define NOPTS AV_NOPTS_VALUE

static bool g_debug;
static volatile sig_atomic_t g_quit;
/* bitstreams to HDMI, as IEC 958 subframes */
static const bool g_bitstream = true;

/* the I2S output to HDMI and the prefix of its sync controls
 * (sunxi-avsync-pcm.c), for stereo and multi-channel PCM; the card of
 * sunxi-hdmi.c by its ID (findHdmiCard()): the H616 registers its analog
 * codec as card 0 */
static const char *g_hdmiCardId = "sunxihdmi";
static std::string g_hdmiDevice = "hw:0,0";
static std::string g_ctlDevice = "hw:0";
static const char *g_device = "hw:0,0";
static std::string g_prefix = "I2S ";
static const char *g_mcDevice = "hw:0,0";
static std::string g_mcPrefix = "I2S ";

static void logMsg(int prio, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (g_debug) {
		va_list aq;
		va_copy(aq, ap);
		fputs("dreamaudiod: ", stderr);
		vfprintf(stderr, fmt, aq);
		fputc('\n', stderr);
		va_end(aq);
	}
	vsyslog(prio, fmt, ap);
	va_end(ap);
}

#define LOG(...) logMsg(LOG_INFO, __VA_ARGS__)
#define DBG(...) do { if (g_debug) logMsg(LOG_DEBUG, __VA_ARGS__); } while (0)

static std::string readFile(const char *path)
{
	std::ifstream f(path);
	std::string s;
	std::getline(f, s, '\0');
	return s;
}

/* the enigma2 settings, reread when the file changes */
class Settings
{
	std::map<std::string, std::string> m_values;
	time_t m_mtime = 0;

public:
	void load()
	{
		struct stat st;
		if (stat("/etc/enigma2/settings", &st) < 0 || st.st_mtime == m_mtime)
			return;
		m_mtime = st.st_mtime;
		m_values.clear();
		std::ifstream f("/etc/enigma2/settings");
		std::string line;
		while (std::getline(f, line)) {
			size_t eq = line.find('=');
			if (eq != std::string::npos && line[0] != '#')
				m_values[line.substr(0, eq)] = line.substr(eq + 1);
		}
	}

	std::string get(const char *key, const char *def = "")
	{
		load();
		auto it = m_values.find(key);
		return it == m_values.end() ? def : it->second;
	}

	int getInt(const char *key, int def)
	{
		std::string v = get(key);
		return v.empty() ? def : atoi(v.c_str());
	}
};

static Settings g_settings;

/* the output of a codec as the driver holds it, else as enigma2 saved it
 * or its default in the audio setup */
static std::string audioMode(const char *name, const char *key, const char *def)
{
	std::string value = readFile((std::string("/proc/stb/audio/") + name).c_str());
	value.erase(value.find_last_not_of(" \n") + 1);
	return value.empty() ? g_settings.get(key, def) : value;
}

/* the DRM directory of the HDMI connector, empty without one */
static std::string hdmiConnector()
{
	static std::string path;
	if (!path.empty())
		return path;
	DIR *dir = opendir("/sys/class/drm");
	if (!dir)
		return path;
	while (struct dirent *e = readdir(dir))
		if (strstr(e->d_name, "-HDMI-A-")) {
			path = std::string("/sys/class/drm/") + e->d_name;
			break;
		}
	closedir(dir);
	return path;
}

static bool hdmiConnected()
{
	std::string dir = hdmiConnector();
	return !dir.empty() && readFile((dir + "/status").c_str()).compare(0, 9, "connected") == 0;
}

/* "HDMI audio source" of Enigma2: spdif serves a receiver on the optical
 * output, the HDMI sink gets the same signal and is not asked */
static bool spdifSource()
{
	return readFile("/proc/stb/hdmi/audio_source").compare(0, 5, "spdif") == 0;
}

/* audio source bluetooth: the A2DP device BTDevicesManager connected */
static bool bluetoothSource()
{
	return readFile("/proc/stb/hdmi/audio_source").compare(0, 9, "bluetooth") == 0;
}

/* a short audio descriptor of the EDID (CTA-861-G 7.5.2): audio format
 * code, and the extension type for code 15 */
static bool sinkSad(int code, int ext = -1)
{
	std::string dir = hdmiConnector();
	if (dir.empty())
		return false;
	std::ifstream f(dir + "/edid", std::ios::binary);
	std::vector<uint8_t> edid((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	for (size_t block = 128; block + 128 <= edid.size(); block += 128) {
		const uint8_t *b = &edid[block];
		if (b[0] != 0x02)
			continue;
		size_t end = b[2] >= 4 && b[2] <= 127 ? b[2] : 4;
		for (size_t i = 4; i < end; i += 1 + (b[i] & 0x1f)) {
			size_t len = b[i] & 0x1f;
			if ((b[i] >> 5) != 1 || i + 1 + len > end)
				continue;
			for (size_t sad = i + 1; sad + 3 <= i + 1 + len; sad += 3) {
				if (((b[sad] >> 3) & 0x0f) != code)
					continue;
				if (ext < 0 || (b[sad + 2] >> 3) == ext)
					return true;
			}
		}
	}
	return false;
}

static bool sinkDecodes(AVCodecID codec)
{
	switch (codec) {
	case AV_CODEC_ID_AC3: return sinkSad(2);
	case AV_CODEC_ID_EAC3: return sinkSad(10);
	case AV_CODEC_ID_DTS: return sinkSad(7) || sinkSad(11);
	case AV_CODEC_ID_TRUEHD: return sinkSad(12);
	case AV_CODEC_ID_AC4: return sinkSad(15, 12);
	default: return false;
	}
}

/* high bitrate audio (DTS-HD MA, TrueHD as MAT) goes over the
 * eight-channel I2S route to HDMI when the sink lists the format */
static bool sinkHbr(AVCodecID codec)
{
	switch (codec) {
	case AV_CODEC_ID_DTS: return sinkSad(11);
	case AV_CODEC_ID_TRUEHD: return sinkSad(12);
	default: return false;
	}
}

/* the most LPCM channels of the short audio descriptors, 2 without EDID */
static int sinkLpcmChannels()
{
	std::string dir = hdmiConnector();
	if (dir.empty())
		return 2;
	std::ifstream f(dir + "/edid", std::ios::binary);
	std::vector<uint8_t> edid((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	int most = 2;
	for (size_t block = 128; block + 128 <= edid.size(); block += 128) {
		const uint8_t *b = &edid[block];
		if (b[0] != 0x02)
			continue;
		size_t end = b[2] >= 4 && b[2] <= 127 ? b[2] : 4;
		for (size_t i = 4; i < end; i += 1 + (b[i] & 0x1f)) {
			size_t len = b[i] & 0x1f;
			if ((b[i] >> 5) != 1 || i + 1 + len > end)
				continue;
			for (size_t sad = i + 1; sad + 3 <= i + 1 + len; sad += 3)
				if (((b[sad] >> 3) & 0x0f) == 1)
					most = std::max(most, (b[sad] & 7) + 1);
		}
	}
	return most;
}

/*
 * HDMI takes one of the two FIFOs at a time (hdmi-codec: "Only one
 * simultaneous stream supported!"). When the other one is still open, the
 * open of ours goes through, but its HDMI back end fails to start and the
 * stream runs silent until the next open. That happens when Enigma2
 * restarts the service while a browser (HbbTV, Chromium2) still plays on
 * the I2S FIFO through the ALSA default device. So an open waits until the
 * other FIFO of a "hw:C,D" device is closed.
 */
static bool otherHdmiFifoOpen(const char *device)
{
	unsigned int card, dev;

	if (sscanf(device, "hw:%u,%u", &card, &dev) != 2 || dev > 1)
		return false;
	char path[64];
	snprintf(path, sizeof(path), "/proc/asound/card%u/pcm%up/sub0/status",
		 card, dev ^ 1);
	FILE *f = fopen(path, "r");
	if (!f)
		return false;
	char line[64] = "";
	bool open = fgets(line, sizeof(line), f) && strncmp(line, "closed", 6);
	fclose(f);
	return open;
}

/* the sampling frequency of the consumer channel status (IEC 60958-3) */
static uint8_t iecFs(unsigned int rate)
{
	switch (rate) {
	case 32000: return IEC958_AES3_CON_FS_32000;
	case 44100: return IEC958_AES3_CON_FS_44100;
	case 88200: return IEC958_AES3_CON_FS_88200;
	case 96000: return IEC958_AES3_CON_FS_96000;
	case 176400: return IEC958_AES3_CON_FS_176400;
	case 192000: return IEC958_AES3_CON_FS_192000;
	default: return IEC958_AES3_CON_FS_48000;
	}
}

/*
 * The S/PDIF output of the H6 (sun4i-spdif) is a sound card of its own. It
 * plays what goes to HDMI: PCM in two channels, a bitstream as its 16-bit
 * IEC 61937 words with the non-audio bit in the channel status (the
 * controller adds preambles and parity itself), see convert() for the
 * sample format, and the eight channels of
 * multi-channel PCM as a stereo downmix. High bitrate audio does not fit:
 * S/PDIF stays silent then. It waits until the kernel sync has started
 * HDMI and then holds the delay of HDMI, by dropping data or adding
 * silence, so both play the same audio at the same time.
 */
class SpdifMirror
{
	std::string m_device;
	snd_pcm_t *m_pcm = nullptr;
	snd_ctl_t *m_ctl = nullptr;
	snd_ctl_elem_value_t *m_iecElem = nullptr;
	unsigned int m_rate = 0;
	unsigned int m_inChannels = 0;
	unsigned int m_inBytes = 0;
	bool m_bitstream = false;
	/* following HDMI; until then nothing is written */
	bool m_running = false;
	std::vector<int32_t> m_buf;
	std::vector<int32_t> m_zeros;
	bool m_failed = false;

	/* the driver takes the channel status from this control, and
	 * hw_params clears its non-audio bit: written after hw_params */
	void setStatus()
	{
		if (!m_iecElem)
			return;
		snd_aes_iec958_t iec = {};
		iec.status[0] = (m_bitstream ? IEC958_AES0_NONAUDIO : 0) | IEC958_AES0_CON_NOT_COPYRIGHT;
		iec.status[1] = IEC958_AES1_CON_ORIGINAL | IEC958_AES1_CON_PCM_CODER;
		iec.status[3] = iecFs(m_rate);
		iec.status[4] = IEC958_AES4_CON_MAX_WORDLEN_24 | IEC958_AES4_CON_WORDLEN_24_20;
		snd_ctl_elem_value_set_iec958(m_iecElem, &iec);
		if (snd_ctl_elem_write(m_ctl, m_iecElem) < 0)
			LOG("S/PDIF: no channel status");
	}

	/*
	 * S32_LE, the sample in the upper bits: the H6 controller takes the
	 * FIFO word from its top (TXIM 0), and the two-byte DMA of S16_LE
	 * puts 16-bit samples into its lower half, 48 dB down; a bitstream
	 * then shows as quiet PCM. Two 16-bit channels as they are, or eight
	 * channels of S24_LE in 32 bits in the HDMI slots (FL FR LFE FC RL RR
	 * RLC RRC) mixed down, the centre and the surrounds at -3 dB,
	 * normalised as ITU-R BS.775.
	 */
	void convert(const uint8_t *data, size_t frames)
	{
		m_buf.resize(frames * 2);
		if (m_inChannels == 2) {
			for (size_t i = 0; i < frames * 2; i++) {
				int16_t v;
				memcpy(&v, data + i * 2, 2);
				m_buf[i] = (int32_t)((uint32_t)(uint16_t)v << 16);
			}
			return;
		}
		for (size_t f = 0; f < frames; f++) {
			int32_t s[8];
			memcpy(s, data + f * 32, sizeof(s));
			double l = 0.4142 * s[0] + 0.2929 * (s[3] + (double)s[4] + s[6]);
			double r = 0.4142 * s[1] + 0.2929 * (s[3] + (double)s[5] + s[7]);
			m_buf[f * 2] = (int32_t)((uint32_t)std::clamp(lrint(l), -8388608L, 8388607L) << 8);
			m_buf[f * 2 + 1] = (int32_t)((uint32_t)std::clamp(lrint(r), -8388608L, 8388607L) << 8);
		}
	}

	/* false: the PCM is gone or stopped, the next write starts over */
	bool writeAll(const int32_t *buf, size_t frames)
	{
		while (frames > 0) {
			snd_pcm_sframes_t n = snd_pcm_writei(m_pcm, buf, frames);
			if (n == -EAGAIN)
				return true;	/* full: the rest is dropped */
			if (n < 0) {
				DBG("S/PDIF writei: %s", snd_strerror(n));
				snd_pcm_prepare(m_pcm);
				return false;
			}
			buf += n * 2;
			frames -= n;
		}
		return true;
	}

public:
	SpdifMirror()
	{
		int card = -1;
		while (snd_card_next(&card) == 0 && card >= 0) {
			char *name = nullptr;
			bool match = snd_card_get_name(card, &name) == 0 && name &&
				strcasestr(name, "spdif");
			free(name);
			if (match)
				break;
		}
		if (card < 0)
			return;
		std::string hw = "hw:" + std::to_string(card);
		if (snd_ctl_open(&m_ctl, hw.c_str(), 0) < 0) {
			m_ctl = nullptr;
			return;
		}
		m_device = hw + ",0";
		snd_ctl_elem_value_malloc(&m_iecElem);
		snd_ctl_elem_value_set_interface(m_iecElem, SND_CTL_ELEM_IFACE_PCM);
		snd_ctl_elem_value_set_name(m_iecElem, "IEC958 Playback Default");
		if (snd_ctl_elem_read(m_ctl, m_iecElem) < 0) {
			snd_ctl_elem_value_free(m_iecElem);
			m_iecElem = nullptr;
		}
		LOG("S/PDIF output %s", m_device.c_str());
	}

	~SpdifMirror()
	{
		close();
		if (m_iecElem)
			snd_ctl_elem_value_free(m_iecElem);
		if (m_ctl)
			snd_ctl_close(m_ctl);
	}

	bool active() const { return m_pcm != nullptr; }

	/* the format HDMI plays; buffer: the frames of the HDMI buffer */
	void open(unsigned int rate, bool bitstream, unsigned int channels,
		  unsigned int sampleBytes, snd_pcm_uframes_t buffer)
	{
		close();
		if (m_device.empty())
			return;
		/* high bitrate audio: four pairs at 192 kHz */
		if (bitstream ? channels != 2 :
		    !(channels == 2 && sampleBytes == 2) && !(channels == 8 && sampleBytes == 4))
			return;
		int err = snd_pcm_open(&m_pcm, m_device.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
		if (err < 0) {
			if (!m_failed)
				LOG("open %s: %s", m_device.c_str(), snd_strerror(err));
			m_failed = true;
			m_pcm = nullptr;
			return;
		}
		snd_pcm_hw_params_t *hw;
		snd_pcm_hw_params_alloca(&hw);
		snd_pcm_hw_params_any(m_pcm, hw);
		snd_pcm_hw_params_set_access(m_pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
		snd_pcm_hw_params_set_format(m_pcm, hw, SND_PCM_FORMAT_S32_LE);
		snd_pcm_hw_params_set_channels(m_pcm, hw, 2);
		err = snd_pcm_hw_params_set_rate(m_pcm, hw, rate, 0);
		/* room for all HDMI holds, and more */
		snd_pcm_uframes_t period = (snd_pcm_uframes_t)rate * 1024 / 48000;
		snd_pcm_uframes_t size = buffer + 4 * period;
		snd_pcm_hw_params_set_period_size_near(m_pcm, hw, &period, nullptr);
		snd_pcm_hw_params_set_buffer_size_near(m_pcm, hw, &size);
		if (err < 0 || (err = snd_pcm_hw_params(m_pcm, hw)) < 0) {
			if (!m_failed)
				LOG("S/PDIF %u Hz: %s", rate, snd_strerror(err));
			m_failed = true;
			close();
			return;
		}
		m_failed = false;
		m_rate = rate;
		m_inChannels = channels;
		m_inBytes = sampleBytes;
		m_bitstream = bitstream;
		m_running = false;
		setStatus();
	}

	void close()
	{
		if (m_pcm) {
			snd_pcm_drop(m_pcm);
			snd_pcm_close(m_pcm);
			m_pcm = nullptr;
		}
		m_running = false;
	}

	void flush()
	{
		if (m_pcm && m_running) {
			snd_pcm_drop(m_pcm);
			snd_pcm_prepare(m_pcm);
		}
		m_running = false;
	}

	/* frames as they went to HDMI; hdmiDelay: the frames HDMI holds after
	 * writing them, < 0 while the kernel sync has not started HDMI */
	void write(const uint8_t *data, size_t frames, snd_pcm_sframes_t hdmiDelay)
	{
		if (!m_pcm || !frames)
			return;
		if (hdmiDelay < 0) {
			flush();
			return;
		}
		snd_pcm_state_t state = snd_pcm_state(m_pcm);
		if (state == SND_PCM_STATE_XRUN || state == SND_PCM_STATE_SUSPENDED) {
			snd_pcm_prepare(m_pcm);
			m_running = false;
		}
		snd_pcm_sframes_t queued = 0;
		if (m_running && snd_pcm_delay(m_pcm, &queued) < 0) {
			snd_pcm_prepare(m_pcm);
			m_running = false;
			queued = 0;
		}
		if (!m_running)
			queued = 0;
		convert(data, frames);
		const int32_t *buf = m_buf.data();
		/* > 0: S/PDIF holds more than HDMI ahead of this block */
		snd_pcm_sframes_t err = queued - (hdmiDelay - (snd_pcm_sframes_t)frames);
		snd_pcm_sframes_t tolerance = m_running ? m_rate / 25 : 0;
		if (err > tolerance) {
			/* a burst cannot be cut: drop it whole, or keep it */
			if (m_bitstream) {
				if (err >= (snd_pcm_sframes_t)frames / 2)
					return;
			} else {
				size_t n = std::min((size_t)err, frames);
				buf += n * 2;
				frames -= n;
			}
		} else if (err < -tolerance) {
			m_zeros.assign((size_t)-err * 2, 0);
			if (!writeAll(m_zeros.data(), (size_t)-err)) {
				m_running = false;
				return;
			}
		}
		m_running = writeAll(buf, frames);
	}
};

/* audio output: ALSA PCM, kernel AV sync controls and the volume */
class Output
{
	SpdifMirror m_spdif;
	snd_pcm_t *m_pcm = nullptr;
	snd_ctl_t *m_ctl = nullptr;
	snd_ctl_elem_value_t *m_ptsElem = nullptr;
	/* "Audio Sync Status": value 5, bit 1 once the sync started the output */
	snd_ctl_elem_value_t *m_statusElem = nullptr;
	snd_ctl_elem_value_t *m_masterElem = nullptr;
	std::string m_device;
	snd_ctl_elem_value_t *m_iecElem = nullptr;
	unsigned int m_rate = 0;
	unsigned int m_channels = 0;
	/* bytes per sample: S16_LE, or S24_LE in 32 bits for eight channels */
	unsigned int m_sampleBytes = 2;
	int m_format = -1;
	/* a bitstream: the callers hand over 16-bit IEC 61937 words, the PCM
	 * takes them as IEC 958 subframes */
	bool m_iec958 = false;
	/* channel status of the subframes and the position in its block of
	 * 192 frames (of 192 subframe pairs for high bitrate audio) */
	uint8_t m_iecStatus[24] = {};
	unsigned int m_iecPos = 0;
	std::vector<uint32_t> m_iecBuf;
	bool m_needPts = true;

	/* without a demux PCR (media player, recording through the DVR
	 * device) the driver starts the system clock from the PTS and paces
	 * against it ("Audio Sync Clock" 1); with a PCR it follows that */
	bool m_sysclock = false;
	bool m_free = false;
	std::string m_prefix;
	/* DMX_GET_STC for outputs without the kernel sync */
	int m_demux = -1;
	/* the output is muted in hardware: a bitstream takes no volume */
	bool m_hwMute = false;

	/* a device that failed to open is tried again after a while */
	std::string m_failed;
	time_t m_failedAt = 0;

	/* Bluetooth out of reach: HDMI plays until it is back */
	bool m_btFallback = false;
	time_t m_btRetryAt = 0;

	/* outputs without the kernel sync keep it here */
	bool m_synced = false;
	std::vector<int64_t> m_errs;
	/* late audio still to drop, beyond the block at hand */
	size_t m_skip = 0;
	std::vector<uint8_t> m_silence;

	/* consumer channel status of a bitstream (IEC 60958-3): non-audio, no
	 * copyright, the category of ALSA's iec958 device and the sampling
	 * frequency of the link; high bitrate audio is one 768 kHz stream */
	void setIecStatus(unsigned int rate, bool hbr)
	{
		memset(m_iecStatus, 0, sizeof(m_iecStatus));
		m_iecStatus[0] = IEC958_AES0_NONAUDIO | IEC958_AES0_CON_NOT_COPYRIGHT;
		m_iecStatus[1] = IEC958_AES1_CON_ORIGINAL | IEC958_AES1_CON_PCM_CODER;
		uint8_t fs = IEC958_AES3_CON_FS_48000;
		if (hbr)
			fs = IEC958_AES3_CON_FS_768000;
		else if (rate == 32000)
			fs = IEC958_AES3_CON_FS_32000;
		else if (rate == 44100)
			fs = IEC958_AES3_CON_FS_44100;
		else if (rate == 88200)
			fs = IEC958_AES3_CON_FS_88200;
		else if (rate == 96000)
			fs = IEC958_AES3_CON_FS_96000;
		else if (rate == 176400)
			fs = IEC958_AES3_CON_FS_176400;
		else if (rate == 192000)
			fs = IEC958_AES3_CON_FS_192000;
		m_iecStatus[3] = fs;
		m_iecPos = 0;
	}

	/*
	 * IEC 61937 words as IEC 958 subframes (layout of asoundef.h): preamble
	 * Z (0x8) where a channel status block starts, X (0x2) on the first
	 * subframe of a pair, Y (0x4) on the second; the word as the upper 16 of
	 * the 24 sample bits; validity and user bits 0; the channel status bit
	 * of the pair and even parity over bits 4 to 31. High bitrate audio
	 * counts the block in subframe pairs, as on its 768 kHz link.
	 */
	void iecPack(const uint8_t *data, size_t frames)
	{
		const bool hbr = m_channels == 8;
		m_iecBuf.resize(frames * m_channels);
		uint32_t *out = m_iecBuf.data();
		for (size_t f = 0; f < frames; f++) {
			for (unsigned int c = 0; c < m_channels; c++, data += 2) {
				bool first = hbr ? !(c & 1) : c == 0;
				uint32_t s = (uint32_t)(data[0] | data[1] << 8) << 12;
				s |= first ? (m_iecPos ? 0x2 : 0x8) : 0x4;
				if (m_iecStatus[m_iecPos >> 3] & (1 << (m_iecPos & 7)))
					s |= 1u << 30;
				if (__builtin_parity(s & ~0xfu))
					s |= 1u << 31;
				*out++ = s;
				if (hbr ? (c & 1) : c == m_channels - 1)
					m_iecPos = (m_iecPos + 1) % 192;
			}
		}
	}

	void setControlInt(const char *name, long value)
	{
		if (!m_ctl)
			return;
		snd_ctl_elem_value_t *v;
		snd_ctl_elem_value_alloca(&v);
		snd_ctl_elem_value_set_interface(v, SND_CTL_ELEM_IFACE_MIXER);
		snd_ctl_elem_value_set_name(v, name);
		snd_ctl_elem_value_set_integer(v, 0, value);
		snd_ctl_elem_write(m_ctl, v);
	}

	/* pcm.dreambt of asound.conf plays to pcm.bluetooth, which
	 * BTDevicesManager writes to /etc/alsa/conf.d once a device is
	 * connected: reread the configuration if it is not there yet */
	static snd_pcm_t *openBluetooth()
	{
		snd_pcm_t *pcm = nullptr;
		if (snd_pcm_open(&pcm, "dreambt", SND_PCM_STREAM_PLAYBACK, 0) < 0) {
			snd_config_update_free_global();
			if (snd_pcm_open(&pcm, "dreambt", SND_PCM_STREAM_PLAYBACK, 0) < 0)
				return nullptr;
		}
		return pcm;
	}

	static snd_ctl_elem_value_t *element(const char *name)
	{
		snd_ctl_elem_value_t *v;
		snd_ctl_elem_value_malloc(&v);
		snd_ctl_elem_value_set_interface(v, SND_CTL_ELEM_IFACE_MIXER);
		snd_ctl_elem_value_set_name(v, name);
		return v;
	}

public:
	Output()
	{
		if (snd_ctl_open(&m_ctl, g_ctlDevice.c_str(), 0) < 0) {
			m_ctl = nullptr;
			LOG("no ALSA control device");
			return;
		}
		m_masterElem = element("Master");
		/* Enigma2 looks for the softvol Master of asound.conf once, when it
		 * starts, and has no volume without it. softvol adds the control on
		 * the first open of its PCM, which no player may have done since
		 * boot, and only a saved asound.state of the same card brings it
		 * back: open it once here, before Enigma2 starts. */
		if (snd_ctl_elem_read(m_ctl, m_masterElem) < 0) {
			snd_pcm_t *pcm;
			if (snd_pcm_open(&pcm, "dreamhdmi", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) == 0) {
				snd_pcm_close(pcm);
				LOG("volume control Master added");
			} else {
				LOG("no volume control Master");
			}
		}
		m_iecElem = element("IEC958 Playback Default");
		snd_ctl_elem_value_set_interface(m_iecElem, SND_CTL_ELEM_IFACE_PCM);
		if (snd_ctl_elem_read(m_ctl, m_iecElem) < 0) {
			snd_ctl_elem_value_free(m_iecElem);
			m_iecElem = nullptr;
		}
	}

	~Output()
	{
		close();
		if (m_ptsElem)
			snd_ctl_elem_value_free(m_ptsElem);
		if (m_statusElem)
			snd_ctl_elem_value_free(m_statusElem);
		if (m_masterElem)
			snd_ctl_elem_value_free(m_masterElem);
		if (m_iecElem)
			snd_ctl_elem_value_free(m_iecElem);
		if (m_ctl)
			snd_ctl_close(m_ctl);
		if (m_demux >= 0)
			::close(m_demux);
	}

	/* S/PDIF data type, 0 = PCM: the non-audio bit of the channel status,
	 * which the driver sends from the next hw_params on */
	void setFormat(int codec)
	{
		if (!m_iecElem)
			return;
		snd_aes_iec958_t iec;
		snd_ctl_elem_value_get_iec958(m_iecElem, &iec);
		if (codec)
			iec.status[0] |= IEC958_AES0_NONAUDIO;
		else
			iec.status[0] &= ~IEC958_AES0_NONAUDIO;
		snd_ctl_elem_value_set_iec958(m_iecElem, &iec);
		snd_ctl_elem_write(m_ctl, m_iecElem);
	}

	/* 0: HDMI (with the optical output alongside), 1: S/PDIF only or the
	 * HDMI audio source set to S/PDIF; both play the same FIFO, the port
	 * only decides whose capabilities count. 2: Bluetooth, PCM only */
	static int port()
	{
		if (bluetoothSource())
			return 2;
		return hdmiConnected() && !spdifSource() ? 0 : 1;
	}

	int open(unsigned int rate, int format, unsigned int channels = 2)
	{
		int p = port();
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (p == 2 && m_btFallback) {
			snd_pcm_t *bt = nullptr;
			if (now.tv_sec >= m_btRetryAt && (bt = openBluetooth())) {
				snd_pcm_close(bt);
				m_btFallback = false;
				LOG("Bluetooth back, audio on Bluetooth");
			} else {
				if (now.tv_sec >= m_btRetryAt)
					m_btRetryAt = now.tv_sec + 5;
				p = hdmiConnected() ? 0 : 1;
			}
		}
		/* eight channels only over I2S to HDMI; HDMI takes one of the two
		 * FIFOs at a time, close() below frees the other first */
		bool mc = channels > 2 && p != 2;
		const char *device = p == 2 ? "dreambt" : mc ? g_mcDevice : g_device;
		const char *prefix = mc ? g_mcPrefix.c_str() : g_prefix.c_str();

		if (m_pcm && m_device == device && m_rate == rate && m_format == format &&
		    m_channels == channels)
			return 0;
		close();
		if (m_failed == device && now.tv_sec - m_failedAt < 2)
			return -ENODEV;
		setFormat(format);

		int err = 0;
		if (p == 2) {
			m_pcm = openBluetooth();
			if (!m_pcm) {
				LOG("Bluetooth out of reach, audio on HDMI");
				m_btFallback = true;
				m_btRetryAt = now.tv_sec + 5;
				return open(rate, format, channels);
			}
		} else if (otherHdmiFifoOpen(device)) {
			if (m_failed != device)
				LOG("open %s: the other HDMI FIFO is in use, waiting", device);
			err = -EBUSY;
		} else {
			err = snd_pcm_open(&m_pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
		}
		if (err < 0) {
			if (m_failed != device && err != -EBUSY)
				LOG("open %s: %s", device, snd_strerror(err));
			m_failed = device;
			m_failedAt = now.tv_sec;
			m_pcm = nullptr;
			close();
			return err;
		}
		m_failed.clear();
		snd_pcm_hw_params_t *hw;
		snd_pcm_hw_params_alloca(&hw);
		snd_pcm_hw_params_any(m_pcm, hw);
		snd_pcm_hw_params_set_access(m_pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
		/* GXBB plays eight 16-bit channels over I2S as silence (the AIU's
		 * 16-bit 8-channel clock quirk); 24 bits in 32 play fine. A
		 * bitstream goes to the HDMI of the Allwinner SoCs as IEC 958
		 * subframes only. */
		bool iec = format > 0 && p != 2;
		err = snd_pcm_hw_params_set_format(m_pcm, hw, iec ? SND_PCM_FORMAT_IEC958_SUBFRAME_LE :
						   mc ? SND_PCM_FORMAT_S24_LE : SND_PCM_FORMAT_S16_LE);
		if (err < 0) {
			LOG("%s takes no %s", device, iec ? "IEC 958 subframes" : mc ? "S24_LE" : "S16_LE");
			close();
			return err;
		}
		/* Check the selected DAI before starting the bitstream. */
		err = snd_pcm_hw_params_set_channels(m_pcm, hw, channels);
		if (err < 0) {
			LOG("%s takes no %u channels", device, channels);
			close();
			return err;
		}
		snd_pcm_hw_params_set_rate(m_pcm, hw, rate, 0);
		snd_pcm_uframes_t period = (snd_pcm_uframes_t)rate * 1024 / 48000;
		/* Bluetooth holds the whole lead of the stream (up to ~1 s);
		 * a full buffer would delay the audio by its own size */
		snd_pcm_uframes_t buffer = period * (p == 2 || m_free ? 64 : 16);
		snd_pcm_hw_params_set_period_size_near(m_pcm, hw, &period, nullptr);
		snd_pcm_hw_params_set_buffer_size_near(m_pcm, hw, &buffer);
		err = snd_pcm_hw_params(m_pcm, hw);
		if (err < 0) {
			LOG("hw_params %s %u Hz: %s", device, rate, snd_strerror(err));
			close();
			return err;
		}
		snd_pcm_sw_params_t *sw;
		snd_pcm_sw_params_alloca(&sw);
		snd_pcm_sw_params_current(m_pcm, sw);
		/* free play has no PTS to hold the start by: a reserve against a
		 * live source delivering about a second at once (DAB+); a full
		 * buffer holds the source back, refilled after an underrun */
		// File audio can arrive in frames shorter than one DMA period (DTS core
		// carries 512 samples). Prime the PCM ring before the PTS-gated start.
		snd_pcm_uframes_t startFrames = 1;
		if (m_free)
			startFrames = buffer - buffer / 4;
		else if (m_sysclock && !format && p != 2)
			startFrames = std::min(buffer, 4 * period);
		snd_pcm_sw_params_set_start_threshold(m_pcm, sw, startFrames);
		snd_pcm_sw_params_set_stop_threshold(m_pcm, sw, buffer);
		snd_pcm_sw_params(m_pcm, sw);

		m_device = device;
		m_rate = rate;
		m_format = format;
		m_channels = channels;
		/* IEC 958: the callers hand over 16-bit words, see iecPack() */
		m_iec958 = iec;
		m_sampleBytes = mc && !iec ? 4 : 2;
		if (iec)
			setIecStatus(rate, channels == 8);
		m_needPts = true;
		m_synced = false;
		m_skip = 0;

		if (m_ptsElem)
			snd_ctl_elem_value_free(m_ptsElem);
		m_ptsElem = nullptr;
		m_prefix = prefix;
		/* the AIU of meson-gx.dtsi names its controls with the prefix
		 * "AIU " (sound-name-prefix): "AIU SPDIF Audio Sync PTS" */
		/* Bluetooth has no kernel sync: softSync() keeps it */
		for (const std::string &pre : { std::string(prefix), "AIU " + std::string(prefix) }) {
			if (!m_ctl || m_ptsElem || p == 2)
				break;
			std::string name = pre + "Audio Sync PTS";
			m_ptsElem = element(name.c_str());
			if (snd_ctl_elem_read(m_ctl, m_ptsElem) < 0) {
				snd_ctl_elem_value_free(m_ptsElem);
				m_ptsElem = nullptr;
			} else {
				m_prefix = pre;
			}
		}
		if (m_ptsElem)
			setControlInt((m_prefix + "Audio Sync Clock").c_str(), m_sysclock ? 1 : 0);
		if (m_statusElem)
			snd_ctl_elem_value_free(m_statusElem);
		m_statusElem = nullptr;
		if (m_ptsElem) {
			m_statusElem = element((m_prefix + "Audio Sync Status").c_str());
			if (snd_ctl_elem_read(m_ctl, m_statusElem) < 0) {
				snd_ctl_elem_value_free(m_statusElem);
				m_statusElem = nullptr;
			}
		}
		/* S/PDIF plays along with HDMI, not with Bluetooth */
		if (p != 2)
			m_spdif.open(rate, iec, channels, m_sampleBytes, buffer);
		else
			m_spdif.close();
		LOG("output %s (%s%s) %u Hz %u ch %s%s%s", device,
		    p == 2 ? "Bluetooth" : "HDMI",
		    !m_spdif.active() ? "" : mc ? " and S/PDIF stereo downmix" : " and S/PDIF",
		    rate, channels, iec ? "passthrough (IEC 958)" : format ? "passthrough" : "PCM",
		    m_ptsElem ? ", paced by the kernel" : "", m_ptsElem && m_sysclock ? " (system clock)" : "");
		return 0;
	}

	/* closing the output switches the driver back to the demux PCR */
	/* the player clocks the audio itself (AUDIO_SET_AV_SYNC off): no PTS
	 * to the kernel, the output plays as it comes */
	void setFree(bool on)
	{
		if (on == m_free)
			return;
		m_free = on;
		/* a new start drops the kernel's mapping of the last PTS */
		close();
	}

	void setSysclock(bool on)
	{
		if (on == m_sysclock)
			return;
		m_sysclock = on;
		if (m_pcm && m_ptsElem)
			setControlInt((m_prefix + "Audio Sync Clock").c_str(), on ? 1 : 0);
	}

	void close()
	{
		setHwMute(false);
		m_spdif.close();
		if (m_pcm) {
			snd_pcm_drop(m_pcm);
			snd_pcm_close(m_pcm);
			m_pcm = nullptr;
		}
		m_device.clear();
		m_format = -1;
		m_iec958 = false;
	}


	unsigned int frameBytes() const { return m_channels ? m_channels * m_sampleBytes : 4; }
	unsigned int sampleBytes() const { return m_sampleBytes; }

	/* the AIU has no S/PDIF mute: a muted bitstream is written as zeros,
	 * which keeps the pacing and makes the receiver mute */
	void setHwMute(bool on)
	{
		if (on == m_hwMute)
			return;
		m_hwMute = on;
		LOG("passthrough %s", on ? "muted" : "unmuted");
	}

	/*
	 * Volume of the softvol Master control the player sets. The dB value
	 * comes from the TLV of the control, so the range in asound.conf and
	 * asound.state is the only place that defines it.
	 */
	double gain()
	{
		if (!m_masterElem || snd_ctl_elem_read(m_ctl, m_masterElem) < 0)
			return 1.0;
		long v = snd_ctl_elem_value_get_integer(m_masterElem, 0);
		if (v <= 0)
			return 0.0;
		snd_ctl_elem_id_t *id;
		snd_ctl_elem_id_alloca(&id);
		snd_ctl_elem_value_get_id(m_masterElem, id);
		long db;
		if (snd_ctl_convert_to_dB(m_ctl, id, v, &db) < 0)
			return 1.0;
		return pow(10.0, db / 2000.0);
	}

	void flush()
	{
		if (m_pcm) {
			snd_pcm_drop(m_pcm);
			snd_pcm_prepare(m_pcm);
		}
		m_spdif.flush();
		m_needPts = true;
		m_synced = false;
		m_skip = 0;
		m_iecPos = 0;
	}

	/* the frames HDMI holds, -1 while the kernel sync has not started it */
	snd_pcm_sframes_t hdmiDelay()
	{
		if (!m_pcm || snd_pcm_state(m_pcm) != SND_PCM_STATE_RUNNING)
			return -1;
		if (m_statusElem && (snd_ctl_elem_read(m_ctl, m_statusElem) < 0 ||
				     !(snd_ctl_elem_value_get_integer(m_statusElem, 5) & 2)))
			return -1;
		snd_pcm_sframes_t delay;
		if (snd_pcm_delay(m_pcm, &delay) < 0)
			return -1;
		return delay;
	}

	/* silence ahead of the next write */
	void writeSilence(size_t frames)
	{
		m_silence.assign(frames * frameBytes(), 0);
		writeFrames(m_silence.data(), frames);
	}

	/* the kernel's sync target: due when the system clock reaches the PTS
	 * plus 8 ms and the PCM delay; the error in us, late is positive */
	bool syncError(int64_t pts, int64_t &err)
	{
		/* the system time clock of dvb-core, also without a PCR */
		if (m_demux < 0)
			m_demux = ::open("/dev/dvb/adapter0/demux0", O_RDWR | O_CLOEXEC | O_NONBLOCK);
		struct dmx_stc stc = {};
		if (m_demux < 0 || ioctl(m_demux, DMX_GET_STC, &stc) < 0 || !stc.base)
			return false;
		uint32_t scr = (uint32_t)(stc.stc / stc.base);
		std::string delayText = readFile(m_format > 0 ? "/proc/stb/audio/audio_delay_bitstream" :
						 "/proc/stb/audio/audio_delay_pcm");
		int32_t delayPcm = (int32_t)strtoul(delayText.c_str(), nullptr, 16);
		snd_pcm_sframes_t queued = 0;
		if (snd_pcm_state(m_pcm) != SND_PCM_STATE_RUNNING || snd_pcm_delay(m_pcm, &queued) < 0)
			queued = 0;
		int64_t due = (int64_t)(int32_t)((uint32_t)pts - scr) * 100 / 9 + 8000 +
			(int64_t)delayPcm * 100 / 9;
		if (due > 5000000 || due < -5000000)
			return false;
		err = (int64_t)queued * 1000000 / m_rate - due;
		return true;
	}

	/* start in place, then correct what stays off by more than the
	 * jitter of the output latency */
	void softSync(const uint8_t *&data, size_t &frames, int64_t pts)
	{
		int64_t err;
		if (!syncError(pts, err))
			return;
		int64_t fix = 0;
		if (!m_synced) {
			m_synced = true;
			m_errs.clear();
			m_skip = 0;
			fix = err;
			DBG("soft sync start %lld us", (long long)err);
		} else {
			/* frames still to skip are late by design: measuring them
			 * corrected the start twice more (late, then early) */
			if (m_skip)
				return;
			/* the median: single blocks are often far off */
			m_errs.push_back(err);
			if (m_errs.size() < 50)
				return;
			std::nth_element(m_errs.begin(), m_errs.begin() + m_errs.size() / 2, m_errs.end());
			fix = m_errs[m_errs.size() / 2];
			m_errs.clear();
			if (fix > -25000 && fix < 25000)
				return;
			LOG("audio %lld ms %s", (long long)(fix > 0 ? fix : -fix) / 1000,
			    fix > 0 ? "late" : "early");
		}
		size_t n = (size_t)((fix > 0 ? fix : -fix) * m_rate / 1000000);
		if (fix > 0) {
			m_skip = n;
		} else if (n) {
			writeSilence(n < m_rate * 2 ? n : m_rate * 2);
		}
	}

	/* the driver holds, drops or stretches by the PTS; data before the
	 * first PTS after a (re)start cannot be placed */
	void write(const uint8_t *data, size_t frames, int64_t pts)
	{
		if (!m_pcm)
			return;
		/* the AV receiver controls the volume of a bitstream, the mute
		 * of the player still applies */
		setHwMute(m_format > 0 && gain() <= 0.0);
		if (m_free)
			pts = NOPTS;
		else if (pts == NOPTS && m_needPts)
			return;
		if (pts != NOPTS && m_ptsElem) {
			snd_ctl_elem_value_set_integer64(m_ptsElem, 0, pts & 0x1ffffffffLL);
			snd_ctl_elem_write(m_ctl, m_ptsElem);
		} else if (pts != NOPTS) {
			softSync(data, frames, pts);
		}
		if (m_skip && m_format > 0) {
			/* a burst cannot be cut: drop whole writes, the rest of
			 * less than half a burst stays */
			m_needPts = false;
			if (m_skip >= frames / 2) {
				m_skip = m_skip > frames ? m_skip - frames : 0;
				return;
			}
			m_skip = 0;
		}
		if (m_skip) {
			size_t n = m_skip < frames ? m_skip : frames;
			data += n * frameBytes();
			frames -= n;
			m_skip -= n;
		}
		m_needPts = false;
		if (m_hwMute) {
			m_silence.assign(frames * frameBytes(), 0);
			data = m_silence.data();
		}
		writeFrames(data, frames);
	}

	void writeFrames(const uint8_t *data, size_t frames)
	{
		while (frames > 0 && !g_quit) {
			const void *buf = data;
			size_t chunk = frames;
			unsigned int pos = m_iecPos;
			if (m_iec958) {
				chunk = std::min(frames, (size_t)4096);
				iecPack(data, chunk);
				buf = m_iecBuf.data();
			}
			snd_pcm_sframes_t n = snd_pcm_writei(m_pcm, buf, chunk);
			/* the block goes on from what the PCM took */
			if (m_iec958 && n != (snd_pcm_sframes_t)chunk)
				m_iecPos = n >= 0 ? (pos + n * (m_channels == 8 ? 4 : 1)) % 192 :
					   n == -EAGAIN ? pos : 0;
			if (n > 0) {
				if (m_spdif.active())
					m_spdif.write(data, n, hdmiDelay());
				data += n * frameBytes();
				frames -= n;
				continue;
			}
			if (n == -EAGAIN)
				continue;
			DBG("writei: %s", snd_strerror(n));
			if (snd_pcm_recover(m_pcm, n, 1) < 0) {
				close();
				return;
			}
			m_needPts = true;
			m_synced = false;
			return;
		}
	}
};

/* the transport stream of one audio PID: PES, frames, decode or pack */
class Stream
{
	Output &m_out;
	int m_bypass = -1;
	std::vector<uint8_t> m_rawPes;
	int m_channel = AUDIO_STEREO;

	std::vector<uint8_t> m_pesHeader;
	/* the PES of DVD LPCM being collected, its payload length if known */
	std::vector<uint8_t> m_lpcm;
	size_t m_lpcmLen = 0;
	int64_t m_lpcmPts = AV_NOPTS_VALUE;
	bool m_inPes = false;
	int64_t m_pesPts = NOPTS;
	int m_cc = -1;

	AVCodecID m_codec = AV_CODEC_ID_NONE;
	bool m_passthrough = false;
	bool m_hbr = false;
	int m_port = -1;
	/* what the settings and the sink asked for when the codec was opened */
	bool m_wantPassthrough = false;
	bool m_wantHbr = false;
	bool m_wantTranscode = false;
	bool m_wantMultichannel = false;
	/* decoded audio with more than two channels goes out as eight-channel
	 * PCM over I2S instead of a stereo downmix */
	bool m_multichannel = false;
	int64_t m_routeChecked = 0;
	/* when the codec last gave frames; a misprobed stream gives none */
	int64_t m_lastFrames = 0;
	AVCodecParserContext *m_parser = nullptr;
	AVCodecContext *m_parseCtx = nullptr;
	AVCodecContext *m_dec = nullptr;
	SwrContext *m_swr = nullptr;
	AVChannelLayout m_swrLayout = {};
	int m_swrRate = 0;
	AVSampleFormat m_swrFormat = AV_SAMPLE_FMT_NONE;
	/* to 7.1 for multi-channel PCM */
	SwrContext *m_mcSwr = nullptr;
	AVChannelLayout m_mcLayout = {};
	int m_mcRate = 0;
	AVSampleFormat m_mcFormat = AV_SAMPLE_FMT_NONE;
	std::vector<int32_t> m_mcPcm;
	std::vector<int32_t> m_mcOut;
	bool m_ac3Surround = false;
	double m_downmixLimit = 1.0;
	AVFrame *m_frame = nullptr;
	AVPacket *m_pkt = nullptr;
	std::vector<int16_t> m_pcm;

	AVFormatContext *m_spdif = nullptr;
	std::vector<uint8_t> m_burst;
	std::vector<int32_t> m_burst24;
	int64_t m_burstPts = NOPTS;

	/* AAC or E-AC-3 to AC-3 for receivers without them */
	bool m_transcode = false;
	AVCodecContext *m_enc = nullptr;
	SwrContext *m_encSwr = nullptr;
	AVAudioFifo *m_encFifo = nullptr;
	AVFrame *m_encFrame = nullptr;
	AVPacket *m_encPkt = nullptr;
	int64_t m_encPts = NOPTS;

	/* stream data before the codec is known */
	std::vector<std::pair<std::vector<uint8_t>, int64_t>> m_probeChunks;
	std::vector<uint8_t> m_probeData;

	/* PCM of a player, as the Broadcom decoders take it: each PES starts
	 * with "BCMA", the size and a WAVEFORMAT block */
	std::vector<uint8_t> m_pcmIn;
	std::vector<int32_t> m_pcm24;
	unsigned int m_pcmRate = 0;
	unsigned int m_pcmChannels = 0;
	unsigned int m_pcmDepth = 0;
	bool m_pcmLe = true;
	int64_t m_pcmPts = NOPTS;
	AVFrame *m_pcmFrame = nullptr;

	/* DAB+ sends HE-AAC with 960 sample frames as LATM: FFmpeg has no SBR
	 * for that frame length, FAAD2 has */
	NeAACDecHandle m_faad = nullptr;
	std::vector<uint8_t> m_latmAsc;
	std::vector<uint8_t> m_latmPayload;
	bool m_latmFrame960 = false;
	AVFrame *m_faadFrame = nullptr;

	/* AC-4 sync frames: FFmpeg has no parser for them */
	std::vector<uint8_t> m_ac4;
	std::vector<std::pair<size_t, int64_t>> m_ac4Pts;
	std::vector<uint8_t> m_ac4Out;
	unsigned int m_ac4Phase = 0;

	/* the codec of the stream, as FFmpeg's raw demuxers see it */
	static AVCodecID probe(const std::vector<uint8_t> &buf)
	{
		static const struct
		{
			const char *name;
			AVCodecID codec;
		} formats[] = {
			{"ac3", AV_CODEC_ID_AC3},
			{"eac3", AV_CODEC_ID_EAC3},
			{"ac4", AV_CODEC_ID_AC4},
			{"aac", AV_CODEC_ID_AAC},
			{"loas", AV_CODEC_ID_AAC_LATM},
			{"mp3", AV_CODEC_ID_MP2},
			{"dts", AV_CODEC_ID_DTS},
			{"dtshd", AV_CODEC_ID_DTS},
			{"truehd", AV_CODEC_ID_TRUEHD},
			{"mlp", AV_CODEC_ID_TRUEHD},
		};
		std::vector<uint8_t> data(buf);
		data.resize(buf.size() + AVPROBE_PADDING_SIZE);
		AVProbeData pd = {};
		pd.filename = "";
		pd.buf = data.data();
		pd.buf_size = (int)buf.size();
		/* a weak guess waits for more data */
		int score = 0;
		const AVInputFormat *fmt = av_probe_input_format3(&pd, 1, &score);
		if (!fmt || score < AVPROBE_SCORE_MAX / 4)
			return AV_CODEC_ID_NONE;
		for (const auto &f : formats)
			if (!strcmp(fmt->name, f.name)) {
				if (f.codec == AV_CODEC_ID_MP2)
					return mpegLayer(buf);
				return f.codec;
			}
		DBG("unknown stream format %s", fmt->name);
		return AV_CODEC_ID_NONE;
	}

	/* a TrueHD access unit with a major sync: FFmpeg's probe wants about
	 * a hundred of them, seconds of audio */
	static bool truehdSync(const std::vector<uint8_t> &buf)
	{
		for (size_t i = 4; i + 4 <= buf.size(); i++) {
			if (buf[i] != 0xf8 || buf[i + 1] != 0x72 || buf[i + 2] != 0x6f || buf[i + 3] != 0xba)
				continue;
			/* the access unit length in 16-bit words ahead of it */
			size_t size = (size_t)(((buf[i - 4] << 8) | buf[i - 3]) & 0xfff) * 2;
			if (size >= 32)
				return true;
		}
		return false;
	}

	/* two MPEG audio frame headers of the same stream a frame apart */
	static bool mpegSync(const std::vector<uint8_t> &buf)
	{
		static const int rates[3] = {44100, 48000, 32000};
		static const int kbps[3][15] = {
			{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
			{0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
			{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
		};

		for (size_t i = 0; i + 4 <= buf.size(); i++) {
			if (buf[i] != 0xff || (buf[i + 1] & 0xf8) != 0xf8 || !(buf[i + 1] & 0x06))
				continue;
			int layer = 3 - ((buf[i + 1] >> 1) & 3);
			int bitrate = buf[i + 2] >> 4;
			int rate = (buf[i + 2] >> 2) & 3;
			if (bitrate == 0 || bitrate == 15 || rate == 3)
				continue;
			int padding = (buf[i + 2] >> 1) & 1;
			size_t size = layer == 0 ?
				(12 * kbps[0][bitrate] * 1000 / rates[rate] + padding) * 4 :
				144 * kbps[layer][bitrate] * 1000 / rates[rate] + padding;
			if (i + size + 2 > buf.size())
				return false;
			if (buf[i + size] == 0xff && (buf[i + size + 1] & 0xfe) == (buf[i + 1] & 0xfe))
				return true;
		}
		return false;
	}

	/* the mp3 demuxer takes all MPEG audio layers */
	static AVCodecID mpegLayer(const std::vector<uint8_t> &buf)
	{
		for (size_t i = 0; i + 1 < buf.size(); i++)
			if (buf[i] == 0xff && (buf[i + 1] & 0xe0) == 0xe0 && (buf[i + 1] & 0x06))
				return (buf[i + 1] & 0x06) == 0x02 ? AV_CODEC_ID_MP3 :
					(buf[i + 1] & 0x06) == 0x06 ? AV_CODEC_ID_MP1 : AV_CODEC_ID_MP2;
		return AV_CODEC_ID_MP2;
	}

	/* passthrough as the settings and the sink allow */
	bool wantPassthrough(AVCodecID codec)
	{
		if (!g_bitstream)
			return false;
		std::string override;
		switch (codec) {
		case AV_CODEC_ID_AC3:
			override = audioMode("ac3", "config.av.downmix_ac3", "True");
			if (override == "False")
				override = "passthrough";
			else if (override == "True")
				override = "downmix";
			break;
		case AV_CODEC_ID_EAC3: override = audioMode("ac3plus", "config.av.transcodeac3plus", "force_ac3"); break;
		case AV_CODEC_ID_DTS:
		case AV_CODEC_ID_TRUEHD: override = hdMode(codec); break;
		case AV_CODEC_ID_AC4: override = audioMode("ac4", "config.av.ac4", "hdmi_best"); break;
		default: return false;
		}
		/* best for the lossless formats: high bitrate when the sink takes
		 * it, else lossless multi-channel PCM rather than the DTS core */
		if (override == "hdmi_best" && (codec == AV_CODEC_ID_DTS ||
		    codec == AV_CODEC_ID_TRUEHD) && Output::port() == 0 &&
		    !sinkHbr(codec) && sinkLpcmChannels() > 2)
			return false;
		bool want = false;
		/* use_hdmi_caps passes what the sink lists; force_dts and
		 * multichannel are decoded, there is no DTS encoder */
		if (override == "passthrough" || override == "hdmi_best" ||
		    override == "use_hdmi_caps" || override == "dts_core")
			want = true;
		else if (override == "downmix" || override == "force_ac3" ||
			 override == "force_dts" || override == "multichannel")
			want = false;
		/* with HDMI as the audio source (port 0) a bitstream goes only
		 * to an HDMI sink that lists the codec, also for passthrough: a
		 * TV or capture device without it plays noise. A receiver on the
		 * optical output next to such a TV takes the HDMI audio source
		 * "spdif" (port 1), then the settings alone count. */
		if (want && Output::port() == 0 && !sinkDecodes(codec))
			want = false;
		/* A2DP carries PCM only */
		if (Output::port() == 2)
			want = false;
		return want;
	}

	/* the setting for DTS(-HD); Enigma2 has no TrueHD setting on this box,
	 * TrueHD follows the DTS-HD one */
	static std::string hdMode(AVCodecID codec)
	{
		std::string dts = audioMode("dtshd", "config.av.dtshd", "downmix");
		if (codec == AV_CODEC_ID_TRUEHD)
			return audioMode("truehd", "config.av.truehd", dts.c_str());
		return dts;
	}

	/* High bitrate transport is exclusive to HDMI. Keep the optical
	 * core/PCM route when the user has switched off HDMI sound. */
	bool wantHbr(AVCodecID codec)
	{
		if (!g_bitstream)
			return false;
		if (codec != AV_CODEC_ID_DTS && codec != AV_CODEC_ID_TRUEHD)
			return false;
		if (codec == AV_CODEC_ID_DTS && hdMode(codec) == "dts_core")
			return false;
		return Output::port() == 0 && sinkHbr(codec);
	}

	/* decoded surround as multi-channel PCM: HDMI only (the optical output
	 * carries two channels), a sink with more than two LPCM channels, and
	 * "multichannel", "hdmi_best" for the HD formats or the multi-channel
	 * PCM switch of Enigma2 */
	bool wantMultichannel(AVCodecID codec)
	{
		if (Output::port() != 0 || sinkLpcmChannels() <= 2)
			return false;
		if (codec == AV_CODEC_ID_DTS || codec == AV_CODEC_ID_TRUEHD) {
			std::string mode = hdMode(codec);
			if (mode == "multichannel" || mode == "hdmi_best")
				return true;
		}
		return readFile("/proc/stb/audio/multichannel_pcm").compare(0, 6, "enable") == 0;
	}

	/* the AC-3 setting asks for stereo PCM */
	static bool ac3Downmix()
	{
		std::string value = audioMode("ac3", "config.av.downmix_ac3", "True");
		return value == "downmix" || value == "True";
	}

	/* AC-3 instead of AAC or E-AC-3 as the settings ask */
	bool wantTranscode(AVCodecID codec)
	{
		std::string value;
		if (codec == AV_CODEC_ID_AAC || codec == AV_CODEC_ID_AAC_LATM)
			value = audioMode("aac_transcode", "config.av.transcodeaac", "off");
		else if (codec == AV_CODEC_ID_EAC3)
			value = audioMode("ac3plus", "config.av.transcodeac3plus", "force_ac3");
		/* E-AC-3 as AC-3 follows the AC-3 setting: with the downmix it is
		 * decoded, a bitstream would take no volume */
		if (codec == AV_CODEC_ID_EAC3 && ac3Downmix())
			return false;
		/* use_hdmi_caps: E-AC-3 the sink does not take goes as AC-3 */
		if (value != "force_ac3" &&
		    !(codec == AV_CODEC_ID_EAC3 && value == "use_hdmi_caps"))
			return false;
		return Output::port() == 1 || (Output::port() == 0 && sinkDecodes(AV_CODEC_ID_AC3));
	}

	/* the driver's S/PDIF formats; HDMI sends high bitrate packets only for
	 * TrueHD and DTS-HD MA, and DTS RAW Mode would announce PCM */
	static int spdifCodec(AVCodecID codec, bool hbr)
	{
		switch (codec) {
		case AV_CODEC_ID_AC3: return 2;
		case AV_CODEC_ID_EAC3: return 4;
		case AV_CODEC_ID_DTS: return hbr ? 8 : 3;
		case AV_CODEC_ID_TRUEHD: return 7;
		default: return 0;
		}
	}

	static int burstWrite(void *opaque, const uint8_t *buf, int size)
	{
		Stream *s = (Stream *)opaque;
		s->m_burst.insert(s->m_burst.end(), buf, buf + size);
		return size;
	}

	bool openPassthrough(AVCodecID codecId, int sampleRate)
	{
		if (avformat_alloc_output_context2(&m_spdif, nullptr, "spdif", nullptr) < 0)
			return false;
		uint8_t *buf = (uint8_t *)av_malloc(65536);
		m_spdif->pb = avio_alloc_context(buf, 65536, 1, this, nullptr, burstWrite, nullptr);
		AVStream *st = avformat_new_stream(m_spdif, nullptr);
		if (!m_spdif->pb || !st)
			return false;
		st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
		st->codecpar->codec_id = codecId;
		st->codecpar->sample_rate = sampleRate;
		/* high bitrate audio: eight channels at 192 kHz carry TrueHD (as
		 * MAT) or DTS-HD with its extensions */
		av_channel_layout_default(&st->codecpar->ch_layout,
					  m_hbr ? 8 : 2);
		st->time_base = AVRational{1, 90000};
		AVDictionary *opts = nullptr;
		if (m_hbr && codecId == AV_CODEC_ID_DTS)
			av_dict_set(&opts, "dtshd_rate", "768000", 0);
		int ret = avformat_write_header(m_spdif, &opts);
		av_dict_free(&opts);
		if (ret < 0)
			return false;
		if (m_hbr)
			return m_out.open(192000, spdifCodec(codecId, true), 8) == 0;
		/* E-AC-3 goes at four times the rate of its audio: the I2S of the
		 * Allwinner HDMI has no S/PDIF clock of its own that would do it */
		return m_out.open(codecId == AV_CODEC_ID_EAC3 ? 192000 : 48000,
				  spdifCodec(codecId, false)) == 0;
	}

	/* a frame as IEC 61937 bursts; one burst may take several frames */
	void writeBurst(AVPacket *pkt)
	{
		m_lastFrames = nowMs();
		if (m_burst.empty() && m_burstPts == NOPTS)
			m_burstPts = pkt->pts;
		if (av_write_frame(m_spdif, pkt) < 0)
			return;
		avio_flush(m_spdif->pb);
		/* the muxer writes 16-bit words; eight channels take them as S24_LE */
		unsigned int words = m_out.sampleBytes() == 4 ? 2 : 1;
		size_t inFrame = m_out.frameBytes() / words;
		size_t frames = m_burst.size() / inFrame;
		if (frames) {
			if (words == 2) {
				m_burst24.resize(frames * inFrame / 2);
				for (size_t i = 0; i < m_burst24.size(); i++)
					m_burst24[i] = (int32_t)(int16_t)(m_burst[i * 2] | (m_burst[i * 2 + 1] << 8)) * 256;
				m_out.write((const uint8_t *)m_burst24.data(), frames, m_burstPts);
			} else {
				m_out.write(m_burst.data(), frames, m_burstPts);
			}
			m_burst.erase(m_burst.begin(), m_burst.begin() + frames * inFrame);
			m_burstPts = NOPTS;
		}
	}

	void closePassthrough()
	{
		if (!m_spdif)
			return;
		if (m_spdif->pb) {
			av_freep(&m_spdif->pb->buffer);
			avio_context_free(&m_spdif->pb);
		}
		avformat_free_context(m_spdif);
		m_spdif = nullptr;
		m_burst.clear();
		m_burstPts = NOPTS;
	}

	bool openDecoder()
	{
		const AVCodec *codec = avcodec_find_decoder(m_codec);
		if (!codec)
			return false;
		m_dec = avcodec_alloc_context3(codec);
		m_dec->pkt_timebase = AVRational{1, 90000};
		/* AC-3 keeps the surround channels for the AC-3 encoder and for
		 * multi-channel PCM */
		if (!m_transcode && !m_multichannel)
			av_opt_set(m_dec, "downmix", "stereo", AV_OPT_SEARCH_CHILDREN);
		if (m_codec == AV_CODEC_ID_AC3 || m_codec == AV_CODEC_ID_EAC3) {
			av_opt_set_int(m_dec, "target_level", -24, AV_OPT_SEARCH_CHILDREN);
			av_opt_set_int(m_dec, "heavy_compr", 1, AV_OPT_SEARCH_CHILDREN);
		}
		return avcodec_open2(m_dec, codec, nullptr) == 0;
	}

	static int64_t nowMs()
	{
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
	}

	bool start(AVCodecID codecId)
	{
		m_codec = codecId;
		m_lastFrames = nowMs();
		if (m_codec != AV_CODEC_ID_AC4 && m_codec != AV_CODEC_ID_PCM_DVD) {
			m_parser = av_parser_init(m_codec);
			if (!m_parser)
				return false;
		}
		const AVCodec *codec = avcodec_find_decoder(m_codec);
		m_parseCtx = avcodec_alloc_context3(codec);
		if (!m_parseCtx)
			return false;
		m_port = Output::port();
		m_wantPassthrough = wantPassthrough(m_codec);
		m_wantTranscode = wantTranscode(m_codec);
		m_routeChecked = nowMs();
		m_passthrough = m_wantPassthrough;
		m_wantHbr = m_wantPassthrough && wantHbr(m_codec);
		m_hbr = m_wantHbr;
		if (m_codec == AV_CODEC_ID_TRUEHD && m_passthrough && !m_hbr)
			m_passthrough = false;
		m_transcode = !m_passthrough && m_wantTranscode;
		m_wantMultichannel = wantMultichannel(m_codec);
		m_multichannel = !m_passthrough && !m_transcode && m_wantMultichannel;
		LOG("stream %s, %s", avcodec_get_name(m_codec),
		    m_hbr ? "high bitrate passthrough" : m_passthrough ? "passthrough" :
		    m_transcode ? "to AC-3" : m_multichannel ? "decode to multi-channel PCM" : "decode");
		return m_passthrough || openDecoder();
	}

	bool openEncoder(AVFrame *f)
	{
		const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AC3);
		if (!codec)
			return false;
		m_enc = avcodec_alloc_context3(codec);
		AVChannelLayout layout;
		if (f->ch_layout.nb_channels > 2)
			layout = AV_CHANNEL_LAYOUT_5POINT1;
		else
			layout = AV_CHANNEL_LAYOUT_STEREO;
		av_channel_layout_copy(&m_enc->ch_layout, &layout);
		m_enc->sample_fmt = AV_SAMPLE_FMT_FLTP;
		m_enc->sample_rate = 48000;
		m_enc->bit_rate = layout.nb_channels > 2 ? 448000 : 192000;
		m_enc->time_base = AVRational{1, 48000};
		if (avcodec_open2(m_enc, codec, nullptr) < 0)
			return false;
		if (swr_alloc_set_opts2(&m_encSwr, &m_enc->ch_layout, AV_SAMPLE_FMT_FLTP, 48000,
					&f->ch_layout, (AVSampleFormat)f->format, f->sample_rate, 0, nullptr) < 0)
			return false;
		av_opt_set_double(m_encSwr, "rematrix_maxval", 1.0, 0);
		if (swr_init(m_encSwr) < 0)
			return false;
		m_encFifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, m_enc->ch_layout.nb_channels,
						m_enc->frame_size * 8);
		m_encFrame = av_frame_alloc();
		m_encPkt = av_packet_alloc();
		LOG("AC-3 %d channels %d kbit/s", m_enc->ch_layout.nb_channels,
		    (int)(m_enc->bit_rate / 1000));
		return m_encFifo && m_encFrame && m_encPkt && openPassthrough(AV_CODEC_ID_AC3, 48000);
	}

	void closeEncoder()
	{
		avcodec_free_context(&m_enc);
		swr_free(&m_encSwr);
		if (m_encFifo)
			av_audio_fifo_free(m_encFifo);
		m_encFifo = nullptr;
		av_frame_free(&m_encFrame);
		av_packet_free(&m_encPkt);
		m_encPts = NOPTS;
	}

	void encodeAc3(AVFrame *f)
	{
		if (!m_enc && !openEncoder(f)) {
			LOG("AC-3 encoder failed, decoding instead");
			closeEncoder();
			closePassthrough();
			m_transcode = false;
			return;
		}
		int max = swr_get_out_samples(m_encSwr, f->nb_samples);
		std::vector<uint8_t *> planes(m_enc->ch_layout.nb_channels);
		if (av_samples_alloc(planes.data(), nullptr, m_enc->ch_layout.nb_channels, max,
				     AV_SAMPLE_FMT_FLTP, 0) < 0)
			return;
		int n = swr_convert(m_encSwr, planes.data(), max, (const uint8_t **)f->extended_data,
				    f->nb_samples);
		/* the PTS of the first sample waiting for the encoder */
		if (f->pts != NOPTS && av_audio_fifo_size(m_encFifo) == 0)
			m_encPts = f->pts;
		if (n > 0)
			av_audio_fifo_write(m_encFifo, (void **)planes.data(), n);
		av_freep(&planes[0]);

		int size = m_enc->frame_size;
		while (av_audio_fifo_size(m_encFifo) >= size) {
			av_frame_unref(m_encFrame);
			m_encFrame->nb_samples = size;
			m_encFrame->format = AV_SAMPLE_FMT_FLTP;
			m_encFrame->sample_rate = 48000;
			av_channel_layout_copy(&m_encFrame->ch_layout, &m_enc->ch_layout);
			if (av_frame_get_buffer(m_encFrame, 0) < 0)
				return;
			av_audio_fifo_read(m_encFifo, (void **)m_encFrame->data, size);
			int64_t pts = m_encPts;
			if (m_encPts != NOPTS)
				m_encPts += (int64_t)size * 90000 / 48000;
			if (avcodec_send_frame(m_enc, m_encFrame) < 0)
				continue;
			while (avcodec_receive_packet(m_enc, m_encPkt) == 0) {
				m_encPkt->pts = pts;
				writeBurst(m_encPkt);
				av_packet_unref(m_encPkt);
			}
		}
	}

	/* the largest stereo coefficient sum of a layout over that of 5.1 */
	static double downmixHeadroom(const AVChannelLayout &layout)
	{
		AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
		/* libswresample scales the entire 64-by-64 matrix, even for stereo. */
		constexpr int matrixStride = 64;
		if (layout.nb_channels <= 0 || layout.nb_channels > matrixStride)
			return 1.0;
		std::vector<double> matrix(matrixStride * matrixStride);
		if (swr_build_matrix2(&layout, &stereo, M_SQRT1_2, M_SQRT1_2, 0, 1e9, 1.0,
				      matrix.data(), matrixStride, AV_MATRIX_ENCODING_NONE, nullptr) < 0)
			return 1.0;
		double sum = 0;
		for (int out = 0; out < 2; out++) {
			double row = 0;
			for (int in = 0; in < layout.nb_channels; in++)
				row += fabs(matrix[out * matrixStride + in]);
			sum = row > sum ? row : sum;
		}
		double sum51 = 1 + 2 * M_SQRT1_2;
		return sum > sum51 ? sum / sum51 : 1.0;
	}

	/* AC-3 or E-AC-3 frame with more than two full band channels */
	static bool ac3Surround(const AVPacket *pkt)
	{
		if (pkt->size < 7 || pkt->data[0] != 0x0b || pkt->data[1] != 0x77)
			return false;
		int acmod = pkt->data[5] >> 3 > 10 ? (pkt->data[4] >> 1) & 7 : pkt->data[6] >> 5;
		return acmod > 2;
	}

	/* the normalized downmix is 6 dB up, peaks are limited */
	void boostDownmix(int n)
	{
		for (int i = 0; i < n; i++) {
			int l = m_pcm[i * 2], r = m_pcm[i * 2 + 1];
			int peak = abs(l) > abs(r) ? abs(l) : abs(r);
			m_downmixLimit += (1.0 - m_downmixLimit) * 1e-4;
			double gain = 2.0 * m_downmixLimit;
			if (peak * gain > 32767.0) {
				gain = 32767.0 / peak;
				m_downmixLimit = gain / 2.0;
			}
			m_pcm[i * 2] = (int16_t)lrint(l * gain);
			m_pcm[i * 2 + 1] = (int16_t)lrint(r * gain);
		}
	}

	/* surround for HDMI as eight-channel PCM. The I2S route takes two or
	 * eight channels; HDMI picks the 7.1 allocation (FL FR LFE FC RL RR RLC
	 * RRC), 5.1 leaves the back pair silent. Rear surrounds of 5.1(back)
	 * and quad are the side pair of 7.1, RL/RR. */
	void pushMultichannel(AVFrame *f)
	{
		int rate = f->sample_rate;
		int outRate = rate == 32000 || rate == 44100 || rate == 48000 ||
			rate == 88200 || rate == 96000 || rate == 176400 || rate == 192000 ? rate : 48000;
		if (!m_mcSwr || m_mcRate != rate || m_mcFormat != f->format ||
		    av_channel_layout_compare(&m_mcLayout, &f->ch_layout)) {
			swr_free(&m_mcSwr);
			AVChannelLayout in = {};
			uint64_t mask = av_channel_layout_subset(&f->ch_layout, ~0ULL);
			const uint64_t side = AV_CH_SIDE_LEFT | AV_CH_SIDE_RIGHT;
			const uint64_t back = AV_CH_BACK_LEFT | AV_CH_BACK_RIGHT;
			const uint64_t between = AV_CH_FRONT_LEFT_OF_CENTER |
				AV_CH_FRONT_RIGHT_OF_CENTER | AV_CH_BACK_CENTER;
			if (f->ch_layout.order == AV_CHANNEL_ORDER_NATIVE &&
			    !(mask & side) && (mask & back) == back && !(mask & between))
				av_channel_layout_from_mask(&in, (mask & ~back) | side);
			else
				av_channel_layout_copy(&in, &f->ch_layout);
			AVChannelLayout out = AV_CHANNEL_LAYOUT_7POINT1;
			int err = swr_alloc_set_opts2(&m_mcSwr, &out, AV_SAMPLE_FMT_S32, outRate,
						      &in, (AVSampleFormat)f->format, rate, 0, nullptr);
			av_channel_layout_uninit(&in);
			if (err < 0 || swr_init(m_mcSwr) < 0) {
				swr_free(&m_mcSwr);
				return;
			}
			char layout[64];
			av_channel_layout_describe(&f->ch_layout, layout, sizeof(layout));
			LOG("multi-channel PCM from %s %d Hz", layout, rate);
			av_channel_layout_uninit(&m_mcLayout);
			av_channel_layout_copy(&m_mcLayout, &f->ch_layout);
			m_mcRate = rate;
			m_mcFormat = (AVSampleFormat)f->format;
		}
		if (m_out.open(outRate, 0, 8) < 0)
			return;
		int max = swr_get_out_samples(m_mcSwr, f->nb_samples);
		m_mcPcm.resize((size_t)max * 8);
		uint8_t *out = (uint8_t *)m_mcPcm.data();
		int n = swr_convert(m_mcSwr, &out, max, (const uint8_t **)f->extended_data, f->nb_samples);
		if (n <= 0)
			return;
		/* 7.1 of FFmpeg: FL FR FC LFE BL BR SL SR; HDMI slots: FL FR LFE FC
		 * RL(side) RR(side) RLC(back) RRC(back) */
		static const int slot[8] = {0, 1, 3, 2, 6, 7, 4, 5};
		double gain = m_out.gain();
		m_mcOut.resize((size_t)n * 8);
		for (int i = 0; i < n; i++) {
			const int32_t *src = &m_mcPcm[(size_t)i * 8];
			int32_t *dst = &m_mcOut[(size_t)i * 8];
			/* S24_LE: the top 24 bits of the decoder's 32 (lossless
			 * DTS-HD MA and TrueHD carry 24) */
			for (int c = 0; c < 8; c++) {
				int32_t v = src[slot[c]] / 256;
				dst[c] = gain < 1.0 ? (int32_t)lrint(v * gain) : v;
			}
		}
		m_out.write((const uint8_t *)m_mcOut.data(), n, f->pts);
	}

	void pushPcm(AVFrame *f)
	{
		m_lastFrames = nowMs();
		if (m_transcode) {
			encodeAc3(f);
			if (m_transcode)
				return;
		}
		if (m_multichannel && f->ch_layout.nb_channels > 2) {
			pushMultichannel(f);
			return;
		}
		int rate = f->sample_rate;
		/* the output runs at the common rates only (AC-4 at video frame
		 * rates decodes to 51.2 kHz) */
		int outRate = rate == 32000 || rate == 44100 || rate == 48000 ? rate : 48000;
		if (!m_swr || m_swrRate != rate || m_swrFormat != f->format ||
		    av_channel_layout_compare(&m_swrLayout, &f->ch_layout)) {
			swr_free(&m_swr);
			AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
			if (swr_alloc_set_opts2(&m_swr, &stereo, AV_SAMPLE_FMT_S16, outRate,
						&f->ch_layout, (AVSampleFormat)f->format, rate, 0, nullptr) < 0)
				return;
			/* no clipping when 5.1 is downmixed; more channels (AC-4 7.1.4)
			 * come out as loud as 5.1 would */
			av_opt_set_double(m_swr, "rematrix_maxval", downmixHeadroom(f->ch_layout), 0);
			if (swr_init(m_swr) < 0) {
				swr_free(&m_swr);
				return;
			}
			char layout[64];
			av_channel_layout_describe(&f->ch_layout, layout, sizeof(layout));
			DBG("PCM from %s %d Hz", layout, rate);
			av_channel_layout_uninit(&m_swrLayout);
			av_channel_layout_copy(&m_swrLayout, &f->ch_layout);
			m_swrRate = rate;
			m_swrFormat = (AVSampleFormat)f->format;
		}
		if (m_out.open(outRate, 0) < 0)
			return;
		int max = swr_get_out_samples(m_swr, f->nb_samples);
		m_pcm.resize((size_t)max * 2);
		uint8_t *out = (uint8_t *)m_pcm.data();
		int n = swr_convert(m_swr, &out, max, (const uint8_t **)f->extended_data, f->nb_samples);
		if (n <= 0)
			return;
		if (m_ac3Surround)
			boostDownmix(n);

		double gain = m_out.gain();
		for (int i = 0; i < n; i++) {
			int16_t l = m_pcm[i * 2], r = m_pcm[i * 2 + 1];
			if (m_channel == AUDIO_MONO_LEFT)
				r = l;
			else if (m_channel == AUDIO_MONO_RIGHT)
				l = r;
			if (gain < 1.0) {
				l = (int16_t)lrint(l * gain);
				r = (int16_t)lrint(r * gain);
			}
			m_pcm[i * 2] = l;
			m_pcm[i * 2 + 1] = r;
		}
		m_out.write((const uint8_t *)m_pcm.data(), n, f->pts);
	}

	struct BitReader
	{
		const uint8_t *p;
		size_t n;
		size_t bit = 0;

		unsigned int read(int bits)
		{
			unsigned int v = 0;
			for (int i = 0; i < bits; i++, bit++)
				v = (v << 1) | (bit / 8 < n ? (p[bit / 8] >> (7 - bit % 8)) & 1 : 0);
			return v;
		}

		bool ok() const { return bit <= n * 8; }
	};

	static void copyBits(BitReader &r, size_t bits, std::vector<uint8_t> &out)
	{
		out.assign((bits + 7) / 8, 0);
		for (size_t i = 0; i < bits; i++)
			if (r.read(1))
				out[i / 8] |= 0x80 >> (i % 8);
	}

	/* the AudioSpecificConfig of a StreamMuxConfig with one program and one
	 * layer of AAC (HE-AAC v1/v2 on an AAC LC core), false for other forms */
	bool latmConfig(BitReader &r)
	{
		if (r.read(1))			/* audioMuxVersion */
			return false;
		r.read(1);			/* allStreamsSameTimeFraming */
		if (r.read(6) || r.read(4) || r.read(3))	/* subframes, programs, layers */
			return false;
		size_t start = r.bit;
		unsigned int aot = r.read(5);
		if (aot == 31)
			aot = 32 + r.read(6);
		if (r.read(4) == 15)
			r.read(24);
		if (!r.read(4))			/* channel configuration from a PCE */
			return false;
		if (aot == 5 || aot == 29) {
			if (r.read(4) == 15)
				r.read(24);
			aot = r.read(5);
			if (aot == 31)
				aot = 32 + r.read(6);
		}
		if (aot != 2)
			return false;
		bool frame960 = r.read(1);
		if (r.read(1))			/* dependsOnCoreCoder */
			r.read(14);
		if (r.read(1))			/* extensionFlag */
			return false;
		size_t end = r.bit;
		if (r.read(3))			/* frameLengthType */
			return false;
		r.read(8);			/* latmBufferFullness */
		if (r.read(1))			/* otherDataPresent */
			return false;
		if (r.read(1))			/* crcCheckPresent */
			r.read(8);
		if (!r.ok())
			return false;
		BitReader asc{r.p, r.n, start};
		copyBits(asc, end - start, m_latmAsc);
		m_latmFrame960 = frame960;
		return true;
	}

	bool openFaad()
	{
		m_faad = NeAACDecOpen();
		if (!m_faad)
			return false;
		NeAACDecConfigurationPtr config = NeAACDecGetCurrentConfiguration(m_faad);
		config->outputFormat = FAAD_FMT_16BIT;
		config->downMatrix = 1;
		NeAACDecSetConfiguration(m_faad, config);
		unsigned long rate = 0;
		unsigned char channels = 0;
		if (NeAACDecInit2(m_faad, m_latmAsc.data(), m_latmAsc.size(), &rate, &channels) < 0) {
			closeFaad();
			return false;
		}
		LOG("AAC with 960 sample frames through FAAD2, %lu Hz %u ch", rate, channels);
		return true;
	}

	void closeFaad()
	{
		if (m_faad)
			NeAACDecClose(m_faad);
		m_faad = nullptr;
	}

	/* a LOAS frame of AAC with 960 sample frames to FAAD2; false when it is
	 * none and FFmpeg decodes it */
	bool faadLatm(AVPacket *pkt)
	{
		BitReader r{pkt->data, (size_t)pkt->size};
		if (pkt->size < 4 || r.read(11) != 0x2b7)
			return false;
		r.read(13);			/* audioMuxLengthBytes */
		if (!r.read(1)) {		/* useSameStreamMux */
			std::vector<uint8_t> asc = m_latmAsc;
			if (!latmConfig(r)) {
				closeFaad();
				m_latmAsc.clear();
				return false;
			}
			if (m_latmAsc != asc)
				closeFaad();
		}
		if (m_latmAsc.empty() || !m_latmFrame960)
			return false;
		if (!m_faad && !openFaad())
			return false;
		size_t len = 0;
		unsigned int v;
		do {
			v = r.read(8);
			len += v;
		} while (v == 255 && r.ok());
		if (!r.ok() || r.bit + len * 8 > (size_t)pkt->size * 8)
			return true;
		copyBits(r, len * 8, m_latmPayload);
		NeAACDecFrameInfo info;
		void *pcm = NeAACDecDecode(m_faad, &info, m_latmPayload.data(), (unsigned long)m_latmPayload.size());
		if (!pcm || info.error || !info.samples || !info.channels)
			return true;
		if (!m_faadFrame)
			m_faadFrame = av_frame_alloc();
		AVFrame *f = m_faadFrame;
		f->format = AV_SAMPLE_FMT_S16;
		f->sample_rate = (int)info.samplerate;
		av_channel_layout_uninit(&f->ch_layout);
		av_channel_layout_default(&f->ch_layout, info.channels);
		f->nb_samples = (int)(info.samples / info.channels);
		f->data[0] = (uint8_t *)pcm;
		f->extended_data = f->data;
		f->pts = pkt->pts;
		pushPcm(f);
		return true;
	}

	void onFrame(AVPacket *pkt)
	{
		if (m_codec == AV_CODEC_ID_AAC_LATM && !m_passthrough && faadLatm(pkt))
			return;
		if (m_passthrough && !m_spdif) {
			if (m_codec == AV_CODEC_ID_DTS && m_parseCtx->profile != AV_PROFILE_DTS_HD_HRA &&
			    m_parseCtx->profile != AV_PROFILE_DTS_HD_MA &&
			    m_parseCtx->profile != AV_PROFILE_DTS_HD_MA_X && m_parseCtx->profile != AV_PROFILE_DTS_HD_MA_X_IMAX)
				m_hbr = false;
			int rate = m_parseCtx->sample_rate ? m_parseCtx->sample_rate : 48000;
			/* An extension substream can be authored without a DTS core. */
			bool corelessDts = m_codec == AV_CODEC_ID_DTS && pkt->size >= 4 &&
				!memcmp(pkt->data, "\x64\x58\x20\x25", 4);
			bool open = (m_hbr || !corelessDts) && openPassthrough(m_codec, rate);
			/* no high bitrate output: DTS passes its core as plain DTS,
			 * TrueHD is decoded */
			if (!open && m_hbr) {
				closePassthrough();
				m_hbr = false;
				if (m_codec == AV_CODEC_ID_DTS && !corelessDts) {
					LOG("stream dts, passthrough of the core");
					open = openPassthrough(m_codec, rate);
				}
			}
			if (!open) {
				closePassthrough();
				m_passthrough = false;
				m_multichannel = !m_transcode && m_wantMultichannel;
				if (!openDecoder())
					return;
			}
		}
		if (m_passthrough) {
			writeBurst(pkt);
			return;
		}
		m_ac3Surround = (m_codec == AV_CODEC_ID_AC3 || m_codec == AV_CODEC_ID_EAC3) && ac3Surround(pkt);
		if (!m_dec || avcodec_send_packet(m_dec, pkt) < 0)
			return;
		while (avcodec_receive_frame(m_dec, m_frame) == 0) {
			pushPcm(m_frame);
			av_frame_unref(m_frame);
		}
	}

	/* frame rate of an AC-4 frame from its TOC (ETSI TS 103 190-1 4.2.3.1),
	 * -1 if it cannot be read; 44.1 kHz streams set rate44 */
	static int ac4FrameRate(const uint8_t *p, size_t n, bool &rate44)
	{
		size_t bit = 0;
		auto read = [&](int bits) {
			unsigned int v = 0;
			for (int i = 0; i < bits; i++, bit++)
				v = (v << 1) | (bit / 8 < n ? (p[bit / 8] >> (7 - bit % 8)) & 1 : 0);
			return v;
		};
		unsigned int version = read(2);
		if (version == 3) {
			bool more;
			do {
				read(2);
				more = read(1);
			} while (more && bit < 64);
		}
		read(10);			/* sequence_counter */
		if (read(1) && read(3))		/* b_wait_frames, wait_frames */
			read(2);		/* br_code */
		rate44 = read(1) == 0;		/* fs_index */
		int index = (int)read(4);
		return bit / 8 < n && index < 14 ? index : -1;
	}

	/* an AC-4 sync frame as an IEC 61937-14 data-burst, data type 24,
	 * repeated at the frame duration on the stereo link */
	void ac4Burst(const uint8_t *frame, size_t size, size_t header, int64_t pts)
	{
		m_lastFrames = nowMs();
		/* IEC 60958 frames per AC-4 frame at 48 kHz, as num / den */
		static const unsigned int period[14][2] = {
			{2002, 1}, {2000, 1}, {1920, 1}, {8008, 5}, {1600, 1}, {1001, 1}, {1000, 1},
			{960, 1}, {4004, 5}, {800, 1}, {480, 1}, {2002, 5}, {400, 1}, {2048, 1},
		};
		bool rate44 = false;
		int index = ac4FrameRate(frame + header, size - header, rate44);
		if (index < 0 || (rate44 && index != 13))
			return;
		if (m_out.open(rate44 ? 44100 : 48000, spdifCodec(AV_CODEC_ID_AC3, false)) < 0)
			return;
		/* NTSC rates: the periods alternate so that five bursts take the
		 * exact duration */
		unsigned int den = period[index][1];
		m_ac4Phase += period[index][0];
		size_t frames = m_ac4Phase / den;
		m_ac4Phase %= den;
		size_t words = frames * 2;
		size_t payload = (size + 1) / 2;
		/* preamble plus two IEC 60958 frames of spacing */
		if (payload + 4 + 4 > words) {
			DBG("AC-4 frame of %zu bytes too large for the burst", size);
			return;
		}
		m_ac4Out.assign(words * 2, 0);
		uint8_t *o = m_ac4Out.data();
		auto put = [&](size_t word, unsigned int v) {
			o[word * 2] = v & 0xff;
			o[word * 2 + 1] = v >> 8;
		};
		put(0, 0xf872);
		put(1, 0x4e1f);
		put(2, 24 | (index << 8));
		put(3, (unsigned int)(size * 8));
		for (size_t i = 0; i < size; i += 2)
			put(4 + i / 2, (frame[i] << 8) | (i + 1 < size ? frame[i + 1] : 0));
		m_out.write(m_ac4Out.data(), frames, pts);
	}

	/* an AC-4 sync frame takes the PTS of the PES packet it starts in */
	void onAc4(const uint8_t *p, size_t n, int64_t pts)
	{
		if (pts != NOPTS)
			m_ac4Pts.push_back({m_ac4.size(), pts});
		m_ac4.insert(m_ac4.end(), p, p + n);
		size_t pos = 0;
		for (;;) {
			while (pos + 2 <= m_ac4.size() &&
			       !(m_ac4[pos] == 0xac && (m_ac4[pos + 1] & 0xfe) == 0x40))
				pos++;
			if (pos + 7 > m_ac4.size())
				break;
			const uint8_t *q = &m_ac4[pos];
			size_t header = 4;
			size_t size = (q[2] << 8) | q[3];
			if (size == 0xffff) {
				header = 7;
				size = (q[4] << 16) | (q[5] << 8) | q[6];
			}
			size_t total = header + size + (q[1] == 0x41 ? 2 : 0);
			if (pos + total > m_ac4.size())
				break;
			int64_t framePts = NOPTS;
			while (!m_ac4Pts.empty() && m_ac4Pts.front().first <= pos) {
				framePts = m_ac4Pts.front().second;
				m_ac4Pts.erase(m_ac4Pts.begin());
			}
			if (m_passthrough) {
				ac4Burst(q, total, header, framePts);
			} else {
				m_pkt->data = (uint8_t *)q;
				m_pkt->size = (int)total;
				m_pkt->pts = framePts;
				m_pkt->dts = NOPTS;
				onFrame(m_pkt);
			}
			pos += total;
		}
		m_ac4.erase(m_ac4.begin(), m_ac4.begin() + pos);
		for (auto &e : m_ac4Pts)
			e.first = e.first > pos ? e.first - pos : 0;
	}

	static uint16_t le16(const uint8_t *p) { return p[0] | (p[1] << 8); }
	static uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t)le16(p + 2) << 16); }

	void onBcma(const uint8_t *p, size_t n, int64_t pts)
	{
		if (n >= 26 && !memcmp(p, "BCMA", 4)) {
			const uint8_t *fmt = p + 8;
			m_pcmLe = le16(fmt) == 0x0001;
			m_pcmChannels = le16(fmt + 2);
			m_pcmRate = le32(fmt + 4);
			m_pcmDepth = le16(fmt + 14);
			if (pts != NOPTS)
				m_pcmPts = pts;
			m_pcmIn.clear();
			p += 26;
			n -= 26;
		}
		unsigned int width = m_pcmDepth / 8;
		size_t frameBytes = (size_t)width * m_pcmChannels;
		if (!frameBytes || !m_pcmRate || m_pcmChannels > 8 || width > 4)
			return;
		m_pcmIn.insert(m_pcmIn.end(), p, p + n);
		size_t frames = m_pcmIn.size() / frameBytes;
		if (!frames)
			return;

		uint8_t *data = m_pcmIn.data();
		AVSampleFormat format = AV_SAMPLE_FMT_S16;
		if (width == 1) {
			format = AV_SAMPLE_FMT_U8;
		} else if (width == 2 && !m_pcmLe) {
			for (size_t i = 0; i < frames * frameBytes; i += 2)
				std::swap(data[i], data[i + 1]);
		} else if (width == 3 || width == 4) {
			/* 24 bit to 32, both orders */
			m_pcm24.resize(frames * m_pcmChannels);
			for (size_t i = 0; i < m_pcm24.size(); i++) {
				const uint8_t *q = data + i * width;
				uint32_t v = 0;
				for (unsigned int b = 0; b < width; b++)
					v |= (uint32_t)q[m_pcmLe ? b : width - 1 - b] << (8 * (4 - width + b));
				m_pcm24[i] = (int32_t)v;
			}
			data = (uint8_t *)m_pcm24.data();
			format = AV_SAMPLE_FMT_S32;
		}

		if (!m_pcmFrame)
			m_pcmFrame = av_frame_alloc();
		AVFrame *f = m_pcmFrame;
		f->format = format;
		f->sample_rate = m_pcmRate;
		av_channel_layout_uninit(&f->ch_layout);
		av_channel_layout_default(&f->ch_layout, m_pcmChannels);
		f->nb_samples = (int)frames;
		f->data[0] = data;
		f->extended_data = f->data;
		f->pts = m_pcmPts;
		pushPcm(f);
		f->data[0] = nullptr;
		if (m_pcmPts != NOPTS)
			m_pcmPts += (int64_t)frames * 90000 / m_pcmRate;
		m_pcmIn.erase(m_pcmIn.begin(), m_pcmIn.begin() + frames * frameBytes);
	}

	void onPayload(const uint8_t *p, size_t n, int64_t pts)
	{
		if (m_codec == AV_CODEC_ID_NONE && n >= 4 && !memcmp(p, "BCMA", 4)) {
			m_codec = AV_CODEC_ID_PCM_S16LE;
			m_lastFrames = nowMs();
			m_port = Output::port();
			/* LPCM with more than two channels (Blu-ray 5.1/7.1) keeps them
			 * when multi-channel PCM is on; pushPcm() checks the count */
			m_wantMultichannel = wantMultichannel(m_codec);
			m_multichannel = m_wantMultichannel;
			LOG("stream pcm%s", m_multichannel ? ", multi-channel when it has more than two" : "");
		}
		if (m_bypass == BYPASS_LPCM) {
			m_lpcm.insert(m_lpcm.end(), p, p + n);
			lpcmComplete();
			return;
		}
		if (m_codec == AV_CODEC_ID_NONE) {
			/* collect a few KB for FFmpeg to tell the codec */
			m_probeChunks.push_back({std::vector<uint8_t>(p, p + n), pts});
			m_probeData.insert(m_probeData.end(), p, p + n);
			/* the player names MPEG audio with bypass 1: FFmpeg needs seconds
			 * of it for a sure guess */
			bool mpeg = m_bypass == 1 && mpegSync(m_probeData);
			/* dvbaudiosink of meta-wetek names TrueHD with bypass 0x12 */
			bool truehd = m_bypass == 0x12 && truehdSync(m_probeData);
			if (m_probeData.size() < 4096 && !mpeg && !truehd)
				return;
			AVCodecID codec = mpeg ? mpegLayer(m_probeData) :
				truehd ? AV_CODEC_ID_TRUEHD : probe(m_probeData);
			if (codec == AV_CODEC_ID_NONE) {
				if (m_probeData.size() > 65536) {
					LOG("unknown audio stream");
					m_probeChunks.clear();
					m_probeData.clear();
				}
				return;
			}
			auto chunks = std::move(m_probeChunks);
			m_probeChunks.clear();
			m_probeData.clear();
			if (!start(codec)) {
				LOG("no %s support", avcodec_get_name(codec));
				resetCodec();
				return;
			}
			for (auto &c : chunks)
				decodePayload(c.first.data(), c.first.size(), c.second);
			return;
		}
		decodePayload(p, n, pts);
	}

	/* DVD LPCM goes to the decoder a PES at a time: the header is only in
	 * the first TS packet of it */
	void flushLpcm()
	{
		std::vector<uint8_t> pes = std::move(m_lpcm);
		m_lpcm.clear();
		m_lpcmLen = 0;
		if (pes.size() <= 7 || pes[0] < 0xa0 || pes[0] > 0xaf)
			return;
		if (m_codec == AV_CODEC_ID_NONE && !start(AV_CODEC_ID_PCM_DVD)) {
			LOG("no %s support", avcodec_get_name(AV_CODEC_ID_PCM_DVD));
			resetCodec();
			return;
		}
		if (m_codec != AV_CODEC_ID_PCM_DVD)
			return;
		/* the decoder takes the format bytes and the samples; it keeps
		 * a sample group split between two packets */
		m_pkt->data = pes.data() + 4;
		m_pkt->size = (int)pes.size() - 4;
		m_pkt->pts = m_lpcmPts;
		m_pkt->dts = NOPTS;
		onFrame(m_pkt);
	}

	void lpcmComplete()
	{
		if (m_lpcmLen && m_lpcm.size() >= m_lpcmLen) {
			m_lpcm.resize(m_lpcmLen);
			flushLpcm();
		}
	}

	void decodePayload(const uint8_t *p, size_t n, int64_t pts)
	{
		if (nowMs() - m_lastFrames > 2000) {
			LOG("no frames from %s, probing again", avcodec_get_name(m_codec));
			resetCodec();
			onPayload(p, n, pts);
			return;
		}
		if (m_codec == AV_CODEC_ID_AC4) {
			onAc4(p, n, pts);
			return;
		}
		if (m_codec == AV_CODEC_ID_PCM_S16LE) {
			onBcma(p, n, pts);
			return;
		}
		while (n > 0) {
			uint8_t *data = nullptr;
			int size = 0;
			int used = av_parser_parse2(m_parser, m_parseCtx, &data, &size, p, (int)n, pts, NOPTS, 0);
			if (used < 0)
				return;
			p += used;
			n -= used;
			pts = NOPTS;
			if (size > 0) {
				m_pkt->data = data;
				m_pkt->size = size;
				m_pkt->pts = m_parser->pts;
				m_pkt->dts = NOPTS;
				onFrame(m_pkt);
			}
		}
	}

	bool onPes(const uint8_t *p, size_t n)
	{
		/* PES header: start code, stream id, length, flags, header length */
		if (n < 9 || p[0] || p[1] || p[2] != 1)
			return false;
		size_t header = 9 + p[8];
		if (header > n)
			return false;
		m_pesPts = NOPTS;
		if ((p[7] & 0x80) && n >= 14)
			m_pesPts = ((int64_t)(p[9] & 0x0e) << 29) | (p[10] << 22) |
				((p[11] & 0xfe) << 14) | (p[12] << 7) | (p[13] >> 1);
		/* passthrough and transcoding depend on the output and the settings */
		if (m_codec != AV_CODEC_ID_NONE && routeChanged())
			resetCodec();
		if (m_bypass == BYPASS_LPCM) {
			/* the previous PES when its length was open */
			flushLpcm();
			size_t len = (p[4] << 8) | p[5];
			m_lpcmLen = len + 6 > header ? len + 6 - header : 0;
			m_lpcmPts = m_pesPts;
			m_lpcm.assign(p + header, p + n);
			m_pesPts = NOPTS;
			lpcmComplete();
			return true;
		}
		/* a player writes the header apart from the payload: the PTS
		 * goes with the payload that follows */
		if (header < n) {
			const uint8_t *q = p + header;
			size_t m = n - header;
			/* raw PCM of dvbaudiosink (GStreamer decoded it: WAV, Vorbis,
			 * FLAC, Opus): each PES starts with the length and the
			 * WAVEFORMATEX, the tag BCMA only on a Dreambox build */
			if (m_bypass == BYPASS_RAW && m >= 22 && memcmp(q, "BCMA", 4)) {
				static const uint8_t tag[4] = { 'B', 'C', 'M', 'A' };
				m_rawPes.assign(tag, tag + 4);
				m_rawPes.insert(m_rawPes.end(), q, q + m);
				q = m_rawPes.data();
				m = m_rawPes.size();
			}
			onPayload(q, m, m_pesPts);
			m_pesPts = NOPTS;
		}
		return true;
	}

	/* the output at once, the settings and the sink once a second */
	bool routeChanged()
	{
		if (Output::port() != m_port)
			return true;
		int64_t now = nowMs();
		if (now - m_routeChecked < 1000)
			return false;
		m_routeChecked = now;
		return wantPassthrough(m_codec) != m_wantPassthrough ||
			(m_wantPassthrough && wantHbr(m_codec)) != m_wantHbr ||
			wantTranscode(m_codec) != m_wantTranscode ||
			wantMultichannel(m_codec) != m_wantMultichannel;
	}

	void resetCodec()
	{
		closeEncoder();
		closePassthrough();
		if (m_parser)
			av_parser_close(m_parser);
		m_parser = nullptr;
		avcodec_free_context(&m_parseCtx);
		avcodec_free_context(&m_dec);
		swr_free(&m_swr);
		av_channel_layout_uninit(&m_swrLayout);
		m_swrRate = 0;
		swr_free(&m_mcSwr);
		av_channel_layout_uninit(&m_mcLayout);
		m_mcRate = 0;
		m_codec = AV_CODEC_ID_NONE;
		m_ac3Surround = false;
		closeFaad();
		m_latmAsc.clear();
		m_probeChunks.clear();
		m_probeData.clear();
		m_ac4.clear();
		m_ac4Pts.clear();
		m_pcmIn.clear();
		m_pcmPts = NOPTS;
		m_pcmRate = 0;
		m_ac4Phase = 0;
		m_passthrough = false;
		m_hbr = false;
		m_transcode = false;
		m_wantPassthrough = false;
		m_wantHbr = false;
		m_wantTranscode = false;
		m_wantMultichannel = false;
		m_multichannel = false;
	}

public:
	explicit Stream(Output &out) : m_out(out)
	{
		m_frame = av_frame_alloc();
		m_pkt = av_packet_alloc();
	}

	~Stream()
	{
		resetCodec();
		av_frame_free(&m_frame);
		av_packet_free(&m_pkt);
		if (m_pcmFrame)
			av_channel_layout_uninit(&m_pcmFrame->ch_layout);
		av_frame_free(&m_pcmFrame);
		if (m_faadFrame)
			av_channel_layout_uninit(&m_faadFrame->ch_layout);
		av_frame_free(&m_faadFrame);
	}

	void setBypass(int bypass)
	{
		if (bypass != m_bypass)
			reset();
		m_bypass = bypass;
	}

	void setChannel(int channel) { m_channel = channel; }

	/* a pause is no stream without frames */
	void resume() { m_lastFrames = nowMs(); }

	/* a new stream: parser, decoder and output start over */
	void reset()
	{
		resetCodec();
		m_pesHeader.clear();
		m_lpcm.clear();
		m_lpcmLen = 0;
		m_inPes = false;
		m_cc = -1;
		m_out.flush();
	}

	void feed(const uint8_t *data, size_t n)
	{
		for (; n >= TS_SIZE; data += TS_SIZE, n -= TS_SIZE) {
			const uint8_t *ts = data;
			if (ts[0] != 0x47 || (ts[1] & 0x80))
				continue;
			int afc = (ts[3] >> 4) & 3;
			if (!(afc & 1))
				continue;
			int cc = ts[3] & 0x0f;
			if (m_cc >= 0 && cc != ((m_cc + 1) & 0x0f) && cc != m_cc)
				m_inPes = false;
			m_cc = cc;
			size_t off = 4;
			if (afc & 2)
				off += 1 + ts[4];
			if (off >= TS_SIZE)
				continue;
			const uint8_t *p = ts + off;
			size_t len = TS_SIZE - off;
			if (ts[1] & 0x40) {
				/* the header is complete in the first packet in practice;
				 * still scrambled it has no start code (the TSC bits stay
				 * set after hardware descrambling) */
				m_inPes = onPes(p, len);
			} else if (m_inPes) {
				onPayload(p, len, m_pesPts);
				m_pesPts = NOPTS;
			}
		}
	}
};

static void onSignal(int)
{
	g_quit = 1;
}

/* the HDMI card by its ID, its controls with the PCM of -D "hw:C,D" */
static void findHdmiCard(bool deviceGiven)
{
	unsigned int card, dev;

	if (deviceGiven) {
		if (sscanf(g_device, "hw:%u,%u", &card, &dev) == 2)
			g_ctlDevice = "hw:" + std::to_string(card);
		return;
	}
	int index = snd_card_get_index(g_hdmiCardId);
	if (index < 0) {
		LOG("no ALSA card %s, HDMI on %s", g_hdmiCardId, g_device);
		return;
	}
	g_ctlDevice = "hw:" + std::to_string(index);
	g_hdmiDevice = g_ctlDevice + ",0";
	g_device = g_mcDevice = g_hdmiDevice.c_str();
}

int main(int argc, char **argv)
{
	const char *path = "/dev/dvb/adapter0/dreamaudio0";
	bool deviceGiven = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-d"))
			g_debug = true;
		else if (!strcmp(argv[i], "-D") && i + 1 < argc) {
			g_device = argv[++i];
			deviceGiven = true;
		} else if (!strcmp(argv[i], "-P") && i + 1 < argc)
			g_prefix = std::string(argv[++i]) + " ";
		else
			path = argv[i];
	}
	openlog("dreamaudiod", LOG_PID, LOG_DAEMON);
	findHdmiCard(deviceGiven);
	signal(SIGTERM, onSignal);
	signal(SIGINT, onSignal);
	av_log_set_level(g_debug ? AV_LOG_WARNING : AV_LOG_QUIET);

	int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		LOG("open %s: %m", path);
		return 1;
	}
	if (ioctl(fd, DREAMAUDIO_SERVICE) < 0) {
		LOG("%s: another service runs: %m", path);
		return 1;
	}
	LOG("serving %s", path);

	Output out;
	Stream stream(out);
	dreamaudio_state state = {};
	bool playing = false;
	uint32_t clearSeq = 0;
	/* small reads: a pause stops the output within a fraction of a second,
	 * a large chunk (seconds of audio) would play on while the clock is held */
	std::vector<uint8_t> buf(TS_SIZE * 32);
	/* a restarted service joins a stream that already plays */
	bool changed = true;

	while (!g_quit) {
		/* in pause the data stays in the buffer */
		struct pollfd pfd = {fd, (short)(state.play_state == AUDIO_PAUSED ? POLLPRI : POLLIN | POLLPRI), 0};
		if (!changed && poll(&pfd, 1, 1000) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (changed || (pfd.revents & POLLPRI)) {
			changed = false;
			dreamaudio_state st;
			if (ioctl(fd, DREAMAUDIO_GET_STATE, &st) == 0) {
				DBG("state seq %u play %u bypass %d channel %u clear %u",
				    st.seq, st.play_state, st.bypass, st.channel, st.clear_seq);
				if (!state.seq)
					clearSeq = st.clear_seq;
				stream.setBypass(st.bypass);
				stream.setChannel(st.channel);
				if (st.clear_seq != clearSeq) {
					clearSeq = st.clear_seq;
					stream.reset();
				}
				if (st.play_state == AUDIO_STOPPED && playing) {
					stream.reset();
					/* media playback needs the PCM */
					out.close();
				} else if (st.play_state == AUDIO_PAUSED && state.play_state == AUDIO_PLAYING) {
					out.flush();
				} else if (st.play_state == AUDIO_PLAYING && state.play_state == AUDIO_PAUSED) {
					stream.resume();
				}
				playing = st.play_state == AUDIO_PLAYING;
				/* the system clock mode only applies without a PCR: a
				 * recording through the DVR device has none, and the
				 * mosaic runs the clock by the window of the audio. With
				 * it the first audio starts the clock and the picture
				 * waits, instead of the late audio being dropped */
				out.setSysclock(true);
				out.setFree(st.source == AUDIO_SOURCE_MEMORY && !st.av_sync);
				state = st;
			}
		}
		/* in pause the data stays in the buffer */
		if ((pfd.revents & POLLIN) && state.play_state != AUDIO_PAUSED) {
			ssize_t n = read(fd, buf.data(), buf.size());
			if (n > 0 && playing)
				stream.feed(buf.data(), n);
		}
	}
	LOG("stopped");
	close(fd);
	return 0;
}
