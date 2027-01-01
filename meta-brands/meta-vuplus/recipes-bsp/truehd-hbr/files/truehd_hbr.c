// SPDX-License-Identifier: GPL-2.0-only
/*
 * TrueHD passthrough for Vu+ 4K receivers with dvb_base.ko: Solo 4K, Uno 4K,
 * Uno 4K SE, Zero 4K, Ultimo 4K, Duo 4K, Duo 4K SE.
 *
 * /dev/truehd_hbr takes IEC 61937 MAT bursts and sends them to HDMI as high
 * bit rate audio. Opening it takes the HDMI audio output from the vendor's
 * driver, closing it (or the end of the program) gives it back.
 *
 * NEXUS_AudioPlayback_Start sends compressed data always as 16 bit audio,
 * although the layers below take 64 bit (high bit rate) as well. That one
 * instruction is changed in memory while the playback is being started and
 * put back at once; no driver file is changed.
 *
 * The driver has only a few audio playbacks and the vendor's server may have
 * all of them. Then the one of the sound card (ALSA) is used: it is taken out
 * of the mixers it plays into and put back when the device is closed. These are
 * the driver's mixer and those of the vendor's server. All of them have to go: a
 * playback does not start with compressed data while one of its mixers feeds an
 * output that takes PCM only, I2S for example (error 8, seen on the Duo 4K).
 *
 * All audio outputs run on the same clock generator (NCO 0) by default, and
 * that has one rate: the one of the output that is running already. With the
 * DVB audio decoder running at 48 kHz the bursts would go out four times too
 * slowly, so HDMI gets a generator of its own for as long as the device is open.
 *
 * On HDMI hotplug and when its audio settings change the vendor's driver takes
 * the output back and stops the playback. Then write() ends with EPIPE: close
 * the device and open it again.
 *
 * The module has to be loaded after the vendor's drivers. All their functions
 * are looked up by name, so depmod sees no dependency (modprobe must never load
 * dvb_base) and nothing of the vendor is needed to build it. A driver that is
 * not known is refused.
 */
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/kallsyms.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <asm/cacheflush.h>

#define FIFO_SIZE	245760u		/* 4 bursts, 80 ms */
#define HBR_RATE	192000u
#define PCM_RATE	48000u
#define ANY_ID		((void *)0xfefefefe)
#define HANDLE_ALSA	5		/* the sound card's playback */
#define HBR_NCO		1		/* 0 is the one all outputs have */
#define NCO_MAX		6
#define MIXERS_MAX	8

/* struct NEXUS_AudioInput: the two words before the pointer to its data */
#define INPUT_TYPE	-8
#define INPUT_HANDLE	-4
#define TYPE_MIXER	7
#define DATA_USERS	12		/* list of the inputs it plays into */

/* struct NEXUS_AudioOutputSettings, the same in all drivers */
#define OUTPUT_NCO	9		/* u32 */
#define OUTPUT_RATE	10		/* u32, 48000 */

/* the vendor's interface, as compiled into dvb_base.ko; larger than used */
struct open_settings { u32 fifo_size, threshold; void *heap; u32 spare[8]; };
struct start_settings {
	u32 timebase, sample_rate, bits, start_threshold;
	u8 stereo, is_signed, loop, compressed;
	u32 callback[4], order, spare[16];
};
struct output_settings { u32 word[32]; };
struct bape_settings { u32 channels; u8 compressed, pad[3]; u32 sample_rate, spare[16]; };
struct play_status { u32 start[10]; u8 started, pad[3]; u32 queued, fifo_size, played, spare[16]; };

static struct {
	/* dvb_base.ko */
	void (*open_defaults)(struct open_settings *);
	void *(*open)(void *id, const struct open_settings *);
	void (*close)(void *);
	void *(*connector)(void *);
	void (*start_defaults)(struct start_settings *);
	int (*start)(void *, const struct start_settings *);
	void (*stop)(void *);
	int (*flush)(void *);
	int (*buffer)(void *, void **, size_t *);
	int (*written)(void *, size_t);
	void (*status)(void *, struct play_status *);
	void *(*hdmi_audio)(void *);
	int (*output_add)(void *output, void *input);
	int (*output_clear)(void *output);
	void (*output_get)(void *output, struct output_settings *);
	int (*output_set)(void *output, const struct output_settings *);
	void (*bape_get)(void *, struct bape_settings *);
	int (*bape_set)(void *, const struct bape_settings *);
	void (*bape_connector)(void *, void **);
	void (*connector_rate)(void *, u32);
	int (*mixer_add)(void *mixer, void *input);
	int (*mixer_remove)(void *mixer, void *input);
	u32 *start_code, *flush_code, *pcm_init_code, *check_code;
	/* dvb-bcm*.ko, bcm_event.ko */
	void *(*get_conf)(void);
	void (*hdmi_connect)(void *hdmi, void *conf);
	void (*hdmi_disconnect)(void *hdmi, void *conf);
	int (*get_btaudio)(void);
	void *(*get_handle)(int);
} nx;

static const struct { const char *name; void *to; } names[] __initconst = {
	{ "NEXUS_AudioPlayback_GetDefaultOpenSettings", &nx.open_defaults },
	{ "NEXUS_AudioPlayback_Open", &nx.open },
	{ "NEXUS_AudioPlayback_Close", &nx.close },
	{ "NEXUS_AudioPlayback_GetConnector", &nx.connector },
	{ "NEXUS_AudioPlayback_GetDefaultStartSettings", &nx.start_defaults },
	{ "NEXUS_AudioPlayback_Start", &nx.start },
	{ "NEXUS_AudioPlayback_Stop", &nx.stop },
	{ "NEXUS_AudioPlayback_Flush", &nx.flush },
	{ "NEXUS_AudioPlayback_GetBuffer", &nx.buffer },
	{ "NEXUS_AudioPlayback_WriteComplete", &nx.written },
	{ "NEXUS_AudioPlayback_GetStatus", &nx.status },
	{ "NEXUS_HdmiOutput_GetAudioConnector", &nx.hdmi_audio },
	{ "NEXUS_AudioOutput_AddInput", &nx.output_add },
	{ "NEXUS_AudioOutput_RemoveAllInputs", &nx.output_clear },
	{ "NEXUS_AudioOutput_GetSettings", &nx.output_get },
	{ "NEXUS_AudioOutput_SetSettings", &nx.output_set },
	{ "BAPE_Playback_GetSettings", &nx.bape_get },
	{ "BAPE_Playback_SetSettings", &nx.bape_set },
	{ "BAPE_Playback_GetConnector", &nx.bape_connector },
	{ "BAPE_Connector_P_SetSampleRate_isr", &nx.connector_rate },
	{ "NEXUS_AudioMixer_AddInput", &nx.mixer_add },
	{ "NEXUS_AudioMixer_RemoveInput", &nx.mixer_remove },
	{ "NEXUS_AudioPlayback_Start_impl", &nx.start_code },
	{ "NEXUS_AudioPlayback_Flush_impl", &nx.flush_code },
	{ "NEXUS_AudioInput_P_CheckOutputMixers", &nx.check_code },
	{ "bcm7335_snd_pcm_init", &nx.pcm_init_code },
	{ "bcm7335_get_conf_data", &nx.get_conf },
	{ "bcm7335_connect_hdmi_audio", &nx.hdmi_connect },
	{ "bcm7335_disconnect_hdmi_audio", &nx.hdmi_disconnect },
	{ "proc_get_btaudio", &nx.get_btaudio },
	{ "brcm_proc_get_handle", &nx.get_handle },
};

/*
 * Where the vendor's struct (bcm7335_get_conf_data) has its mixer and the HDMI
 * output. The first is read from the code of the
 * driver, it tells which of them it is.
 */
static const struct { u32 mixer, hdmi; } layouts[] = {
	{ 0x45ec, 0x44c8 },		/* Solo 4K */
	{ 0x40f4, 0x3fd0 },		/* Uno 4K, Uno 4K SE */
	{ 0x2f94, 0x2e70 },		/* Zero 4K */
	{ 0x59ac, 0x5888 },		/* Ultimo 4K */
	{ 0x5ca4, 0x5b60 },		/* Duo 4K */
	{ 0x54b4, 0x5390 },		/* Duo 4K SE */
};
static int layout = -1;
static int bape_offset;
static int data_offset;

static u32 *site;			/* movne r2, #16 */
#define INSN_16BIT	0x13a02010u	/* movne r2, #16 */
#define INSN_CALLER	0x15942008u	/* ldrne r2, [r4, #8] */

static DEFINE_MUTEX(use);		/* one user at a time */
static DEFINE_MUTEX(io);
static void *conf, *hdmi, *playback;
static void *mixers[MIXERS_MAX];	/* the sound card's playback was in these */
static int mixer_count;			/* set while that playback is used */
static int started;
static int old_nco = -1;		/* set while HDMI has its own */

static u32 * __init find_site(u32 *start)
{
	/* ldrb r3,[r4,#19]; cmp; ldreq r2,[r4,#8]; movne r2,#16; cmp; str r2,[sp,#..] */
	static const u32 seq[] = { 0xe5d43013, 0xe3530000, 0x05942008,
				   INSN_16BIT, 0xe3530000 };
	u32 *found = NULL;
	int i;

	for (i = 0; i < 0x1c0 / 4; i++)
		if (!memcmp(start + i, seq, sizeof(seq)) && (start[i + 5] & 0xfffff000) == 0xe58d2000) {
			if (found)
				return NULL;
			found = start + i + 3;
		}
	return found;
}

/* ldr r0, [r0, #offset]: a playback's handle of the layer below, for BAPE_Playback_Flush */
static int __init find_bape(const u32 *flush)
{
	return (*flush & 0xfffff000) == 0xe5900000 ? *flush & 0xfff : -1;
}

/*
 * push; ldr r5, [r0, #data]; ... ldr r3, [r0, #type]; sub r3, r3, #7: where an
 * audio input has the pointer to its data. The rest is the same in all drivers.
 */
static int __init find_data(const u32 *code)
{
	int i, offset = code[1] & 0xfff;

	if ((code[1] & 0xfffff000) != 0xe5905000)
		return -1;
	for (i = 2; i < 12; i++)
		if (code[i] == (0xe5903000 | (offset + INPUT_TYPE)))
			return offset;
	return -1;
}

/* add r3, r8, #high; ldr r7, [r3, #low]: the mixer for NEXUS_AudioMixer_AddInput */
static int __init find_layout(const u32 *code)
{
	int i, k;

	for (i = 0; i < 0x80 / 4; i++) {
		u32 add = code[i], ldr = code[i + 1], offset;

		if ((add & 0xfffff000) != 0xe2883000 || (ldr & 0xfffff000) != 0xe5937000)
			continue;
		offset = ror32(add & 0xff, (add >> 8 & 15) * 2) + (ldr & 0xfff);
		for (k = 0; k < ARRAY_SIZE(layouts); k++)
			if (layouts[k].mixer == offset)
				return k;
	}
	return -1;
}

static void set_insn(u32 insn)
{
	ACCESS_ONCE(*site) = insn;
	flush_icache_range((unsigned long)site, (unsigned long)(site + 1));
}

static int hbr_start(void)
{
	struct start_settings s;
	int err;

	memset(&s, 0, sizeof(s));
	nx.start_defaults(&s);
	s.sample_rate = HBR_RATE;
	s.bits = 64;
	s.stereo = 1;
	s.is_signed = 1;
	s.loop = 0;
	s.compressed = 1;
	set_insn(INSN_CALLER);
	err = nx.start(playback, &s);
	set_insn(INSN_16BIT);
	pr_info("truehd_hbr: start: %d\n", err);
	if (err)
		return -EIO;
	started = 1;
	return 0;
}

static void *word_at(void *base, int offset)
{
	return *(void **)((char *)base + offset);
}

/* The mixers an input plays into. The list is changed by taking it out of them. */
static int find_mixers(void *input)
{
	void *data = word_at(input, data_offset), *node;
	int count = 0;

	for (node = data ? word_at(data, DATA_USERS) : NULL; node; node = word_at(node, 4)) {
		void *user = word_at(node, 0);

		if ((long)word_at(user, data_offset + INPUT_TYPE) != TYPE_MIXER) {
			pr_warn("truehd_hbr: the sound card plays into something unknown (%ld)\n",
				(long)word_at(user, data_offset + INPUT_TYPE));
			continue;
		}
		if (count == MIXERS_MAX)
			return -1;
		mixers[count++] = word_at(user, data_offset + INPUT_HANDLE);
	}
	return count;
}

static int get_playback(void)
{
	struct open_settings o;
	struct play_status st;
	int i, err;

	mixer_count = 0;
	memset(&o, 0, sizeof(o));
	nx.open_defaults(&o);
	o.fifo_size = FIFO_SIZE;
	o.threshold = FIFO_SIZE / 2;
	playback = nx.open(ANY_ID, &o);
	if (playback) {
		pr_info("truehd_hbr: own playback\n");
		return 0;
	}
	playback = nx.get_handle(HANDLE_ALSA);
	if (!playback) {
		pr_err("truehd_hbr: no audio playback\n");
		return -ENOMEM;
	}
	memset(&st, 0, sizeof(st));
	nx.status(playback, &st);
	if (st.started) {
		pr_err("truehd_hbr: the sound card is playing\n");
		return -EBUSY;
	}
	mixer_count = find_mixers(nx.connector(playback));
	if (mixer_count <= 0) {
		pr_err("truehd_hbr: the sound card's mixers: %d\n", mixer_count);
		mixer_count = 0;
		return -ENODEV;
	}
	for (i = 0; i < mixer_count; i++) {
		err = nx.mixer_remove(mixers[i], nx.connector(playback));
		if (err)
			pr_warn("truehd_hbr: sound card not out of mixer %d: %d\n", i, err);
	}
	nx.flush(playback);
	pr_info("truehd_hbr: sound card's playback, %u bytes, out of %d mixers\n",
		st.fifo_size, mixer_count);
	return 0;
}

/* returns the generator HDMI had, or an error; without an input connected */
static int set_nco(u32 nco)
{
	struct output_settings s;
	u32 old;
	int err;

	memset(&s, 0, sizeof(s));
	nx.output_get(nx.hdmi_audio(hdmi), &s);
	old = s.word[OUTPUT_NCO];
	if (old > NCO_MAX || s.word[OUTPUT_RATE] != 48000) {
		pr_err("truehd_hbr: unknown HDMI audio settings (%u, %u)\n", old,
		       s.word[OUTPUT_RATE]);
		return -EINVAL;
	}
	s.word[OUTPUT_NCO] = nco;
	err = nx.output_set(nx.hdmi_audio(hdmi), &s);
	if (err) {
		pr_err("truehd_hbr: HDMI audio clock %u: %d\n", nco, err);
		return -EIO;
	}
	return old;
}

static void restore_nco(void)
{
	if (old_nco >= 0)
		set_nco(old_nco);
	old_nco = -1;
}

/*
 * It is still set to compressed data, the mixer refuses that (error 8). And its
 * connector still has the rate of the bursts: a mixer without a master takes the
 * rate of the sound card's playback even while that is stopped, so all PCM would
 * go out at 192 kHz until the sound card plays something. The playback is
 * connected to nothing now, so this is only stored and needs no lock.
 */
static void set_pcm(void)
{
	void *bape = *(void **)((char *)playback + bape_offset);
	void *connector = NULL;
	struct bape_settings s;
	int err;

	memset(&s, 0, sizeof(s));
	nx.bape_get(bape, &s);
	s.compressed = 0;
	err = nx.bape_set(bape, &s);
	if (err)
		pr_err("truehd_hbr: sound card not back to PCM: %d\n", err);
	nx.bape_connector(bape, &connector);
	if (connector)
		nx.connector_rate(connector, PCM_RATE);
}

static void put_playback(void)
{
	int i, err, failed = 0;

	if (!mixer_count) {
		nx.close(playback);
		return;
	}
	nx.flush(playback);
	set_pcm();
	for (i = 0; i < mixer_count; i++) {
		err = nx.mixer_add(mixers[i], nx.connector(playback));
		if (!err)
			continue;
		pr_err("truehd_hbr: sound card not back in mixer %d: %d, restart the box\n", i, err);
		failed = 1;
	}
	if (!failed)
		pr_info("truehd_hbr: sound card back in %d mixers\n", mixer_count);
	mixer_count = 0;
}

static int hbr_open(struct inode *inode, struct file *file)
{
	int err;

	if (!mutex_trylock(&use))
		return -EBUSY;
	err = -EBUSY;
	if (nx.get_btaudio())
		goto fail;		/* audio goes to Bluetooth */
	err = -ENODEV;
	conf = nx.get_conf();
	hdmi = conf ? *(void **)((char *)conf + layouts[layout].hdmi) : NULL;
	if (!hdmi)
		goto fail;
	err = get_playback();
	if (err)
		goto fail;
	started = 0;
	nx.hdmi_disconnect(hdmi, conf);
	old_nco = set_nco(HBR_NCO);
	err = old_nco < 0 ? old_nco :
	      nx.output_add(nx.hdmi_audio(hdmi), nx.connector(playback));
	pr_info("truehd_hbr: HDMI audio taken: %d, clock %d -> %d\n", err,
		old_nco, HBR_NCO);
	if (err) {
		restore_nco();
		put_playback();
		nx.hdmi_connect(hdmi, conf);
		err = -EIO;
		goto fail;
	}
	return nonseekable_open(inode, file);
fail:
	playback = NULL;
	mutex_unlock(&use);
	return err;
}

static int hbr_release(struct inode *inode, struct file *file)
{
	if (started)
		nx.stop(playback);
	started = 0;
	nx.output_clear(nx.hdmi_audio(hdmi));
	restore_nco();
	put_playback();
	nx.hdmi_connect(hdmi, conf);
	playback = NULL;
	pr_info("truehd_hbr: HDMI audio given back\n");
	mutex_unlock(&use);
	return 0;
}

static int still_running(void)
{
	struct play_status st;

	memset(&st, 0, sizeof(st));
	nx.status(playback, &st);
	return st.started != 0;
}

/*
 * Playing starts by itself when the driver's buffer is full. EPIPE: the vendor's
 * driver has taken the output back; ETIMEDOUT: HDMI takes no data.
 */
static ssize_t hbr_write(struct file *file, const char __user *data, size_t size, loff_t *pos)
{
	unsigned long stuck = jiffies + 2 * HZ;
	ssize_t done = 0;
	int err = 0;

	if (size & 15)
		return -EINVAL;		/* whole 8 channel samples only */
	if (mutex_lock_interruptible(&io))
		return -ERESTARTSYS;
	for (;;) {
		void *to = NULL;
		size_t room = 0;

		if (started && !still_running()) {
			err = -EPIPE;
			break;
		}
		if (nx.buffer(playback, &to, &room)) {
			err = -EIO;
			break;
		}
		if (!to)
			room = 0;
		room &= ~(size_t)15;
		if (!room && !started) {
			err = hbr_start();
			if (err)
				break;
			stuck = jiffies + 2 * HZ;
			continue;
		}
		if (done == size)
			break;
		if (room) {
			room = min_t(size_t, room, size - done);
			if (copy_from_user(to, data + done, room)) {
				err = -EFAULT;
				break;
			}
			if (nx.written(playback, room)) {
				err = -EIO;
				break;
			}
			done += room;
			stuck = jiffies + 2 * HZ;
			continue;
		}
		if (signal_pending(current)) {
			err = -EINTR;
			break;
		}
		if (time_after(jiffies, stuck)) {
			err = -ETIMEDOUT;
			break;
		}
		usleep_range(2000, 3000);
	}
	mutex_unlock(&io);
	/* These at once: what was written is lost with the rest of the buffer */
	return done && err != -EPIPE && err != -EIO ? done : err;
}

/* every read returns the state now: "started queued fifo played" */
static ssize_t hbr_read(struct file *file, char __user *to, size_t size, loff_t *pos)
{
	struct play_status st;
	char text[64];
	int n;

	memset(&st, 0, sizeof(st));
	nx.status(playback, &st);
	n = scnprintf(text, sizeof(text), "%u %u %u %u\n", st.started, st.queued,
		      st.fifo_size, st.played);
	if (size < n)
		return -EINVAL;
	return copy_to_user(to, text, n) ? -EFAULT : n;
}

static const struct file_operations hbr_fops = {
	.owner = THIS_MODULE,
	.open = hbr_open,
	.release = hbr_release,
	.write = hbr_write,
	.read = hbr_read,
	.llseek = no_llseek,
};

static struct miscdevice hbr_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "truehd_hbr",
	.fops = &hbr_fops,
};

static int __init hbr_init(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		unsigned long address = kallsyms_lookup_name(names[i].name);

		if (!address) {
			pr_err("truehd_hbr: the vendor's driver has no %s\n", names[i].name);
			return -ENOENT;
		}
		*(unsigned long *)names[i].to = address;
	}
	site = find_site(nx.start_code);
	bape_offset = find_bape(nx.flush_code);
	layout = find_layout(nx.pcm_init_code);
	data_offset = find_data(nx.check_code);
	if (!site || layout < 0 || bape_offset < 0 || data_offset < 0) {
		pr_err("truehd_hbr: unknown version of the vendor's driver (%d, %d, %d, %d)\n", !!site,
		       layout, bape_offset, data_offset);
		return -ENOEXEC;
	}
	pr_info("truehd_hbr: driver %d\n", layout);
	return misc_register(&hbr_dev);
}

static void __exit hbr_exit(void)
{
	misc_deregister(&hbr_dev);
}

module_init(hbr_init);
module_exit(hbr_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TrueHD passthrough for Vu+ 4K receivers");
