/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Proc strings are the E2 ABI. SDK calls live in the reader, not the kernel. */
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "proc-av.h"
#include "proc-board.h"
#include "settings-abi.h"
#include "decoder-abi.h"

struct av_token { const char *text; int value; };
static const struct av_token downmix[] = {{"downmix",0},{"passthrough",1},{NULL,0}};
static const struct av_token ac3plus[] = {{"force_ac3",0},{"use_hdmi_caps",1},{"passthrough",2},{NULL,0}};
static const struct av_token dtshd[] = {{"force_dts",0},{"use_hdmi_caps",1},{"passthrough",2},{NULL,0}};
static const struct av_token transcode[] = {{"off",0},{"ac3",1},{NULL,0}};
static const struct av_token multichannel[] = {{"disable",0},{"enable",1},{NULL,0}};
static const struct av_token avl[] = {{"downmix",0},{"none",0},{"dac",0},{"hdmi",1},{"spidf",0},{"spdif",0},{"off",0},{"on",1},{NULL,0}};
static const struct av_token aspect[] = {{"4:3",1},{"16:9",2},{"any",0},{"221:1",3},{NULL,0}};
static const struct av_token policy[] = {{"auto",0},{"bestfit",1},{"letterbox",2},{"panscan",3},{"nonlinear",4},{NULL,0}};
static const struct av_token colorspace[] = {{"auto",-1},{"rgb",0},{"422",1},{"444",2},{"420",3},{NULL,0}};
static const struct av_token colorimetry[] = {{"auto",0},{"bt709",2},{"bt2020cl",9},{"bt2020ncl",10},{NULL,0}};
static const struct av_token hdr[] = {{"none",0},{"auto",1},{"dolby",2},{"hdr10",3},{"hlg",4},{NULL,0}};
static const struct av_token output[] = {{"off",0},{"on",1},{"0",0},{"1",1},{NULL,0}};
static const struct av_token edid[] = {{"strict",0},{"relaxed",1},{"00000000",0},{"00000001",1},{NULL,0}};
static const struct av_token source[] = {{"pcm",0},{"spdif",1},{"8ch",2},{NULL,0}};
static const struct av_token wss[] = {{"auto(4:3_off)",0},{"auto",1},{"off",2},{"4:3",3},{"16:9",4},{NULL,0}};
static const struct av_token avscolor[] = {{"hdmi_rgb",0},{"hdmi_yuv",1},{"hdmi_422",2},{"rgb",3},{"yuv",4},{"cvbs",5},{"svideo",6},{NULL,0}};
static const struct av_token input[] = {{"encoder",0},{"scart",1},{NULL,0}};
static const struct av_token zap[] = {{"mute",0},{"hold",1},{"mutetilllock",2},{"holdtilllock",3},{NULL,0}};
static const struct av_token modes[] = {
	{"576i",1},{"576p",2},{"720p50",3},{"720p",4},{"1080i50",5},{"1080i",6},
	{"1080p24",7},{"1080p25",8},{"1080p30",9},{"1080p50",10},{"1080p",11},
	{"2160p24",12},{"2160p25",13},{"2160p30",14},{"2160p50",15},{"2160p",16},
	{"pal",17},{"ntsc",18},{"480i",19},{"480p",20},{"640X480",22},{NULL,0}
};
enum av_format { AV_DEC, AV_HEX, AV_TOKEN, AV_TEXT, AV_EMPTY, AV_EDID, AV_STATUS,
	AV_WRITE_HEX, AV_WRITE_TOKEN };
struct av_node {
	const char *path; unsigned field, format; int min, max;
	const struct av_token *tokens; const char *text; bool staged;
};
#define TOK(p,f,t) {p,f,AV_TOKEN,0,0,t,NULL,false}
#define NUM(p,f,lo,hi) {p,f,AV_DEC,lo,hi,NULL,NULL,false}
#define HEX(p,f,lo,hi,stage) {p,f,AV_HEX,lo,hi,NULL,NULL,stage}
#define TXT(p,t) {p,0,AV_TEXT,0,0,NULL,t,false}
#define APPLY(p,f) {p,f,AV_EMPTY,0,1,NULL,NULL,false}
#define PEP(p,f,hi) {p,f,AV_WRITE_HEX,0,hi,NULL,NULL,false}
static const struct av_node nodes[] = {
	TOK("audio/ac3",HSET_AC3,downmix), TXT("audio/ac3_choices","downmix passthrough"),
	TOK("audio/dts",HSET_DTS,downmix), TXT("audio/dts_choices","downmix passthrough"),
	TOK("audio/ac3plus",HSET_AC3PLUS,ac3plus), TXT("audio/ac3plus_choices","use_hdmi_caps force_ac3"),
	TOK("audio/dtshd",HSET_DTSHD,dtshd), TXT("audio/dtshd_choices","force_dts use_hdmi_caps"),
	TOK("audio/aac_transcode",HSET_AAC_TRANSCODE,transcode), TXT("audio/aac_transcode_choices","off ac3"),
	TOK("audio/multichannel_pcm",HSET_MULTICHANNEL,multichannel),
	HEX("audio/audio_delay_pcm",HSET_DELAY_PCM,INT_MIN,INT_MAX,false),
	HEX("audio/audio_delay_bitstream",HSET_DELAY_BITSTREAM,INT_MIN,INT_MAX,false),
	TOK("audio/btaudio",HSET_BTAUDIO,output), HEX("audio/btaudio_delay",HSET_BTAUDIO_DELAY,INT_MIN,INT_MAX,false),
	TOK("audio/avl",HSET_AVL,avl), TXT("audio/avl_choices","hdmi spidf"), NUM("audio/j1_mute",HSET_MUTE,0,1),
	TOK("avs/0/colorformat",HSET_AVS_COLOR,avscolor), TOK("avs/0/input",HSET_AVS_INPUT,input),
	TXT("avs/0/input_choices","encoder scart"), NUM("avs/0/volume",HSET_VOLUME,0,63),
	TOK("denc/0/wss",HSET_WSS,wss), TOK("hdmi/audio_source",HSET_AUDIO_SOURCE,source),
	TOK("hdmi/bypass_edid_checking",HSET_EDID_BYPASS,edid),
	{"hdmi/output",HSET_HDMI_OUTPUT,AV_WRITE_TOKEN,0,0,output,NULL,false},
	{"hdmi/raw_edid",0,AV_EDID,0,0,NULL,NULL,false},
	NUM("video/alpha",HSET_ALPHA,0,255), TOK("video/aspect",HSET_ASPECT,aspect),
	TOK("video/policy",HSET_POLICY,policy), TOK("video/policy2",HSET_POLICY2,policy),
	TXT("video/policy_choices","auto bestfit letterbox panscan nonlinear"),
	TXT("video/policy2_choices","auto bestfit letterbox panscan nonlinear"),
	TOK("video/hdmi_colorspace",HSET_COLORSPACE,colorspace), TXT("video/hdmi_colorspace_choices","auto rgb 420 422 444"),
	TOK("video/hdmi_colorimetry",HSET_COLORIMETRY,colorimetry), TOK("video/hdmi_hdrtype",HSET_HDR,hdr),
	TOK("video/videomode_24hz",HSET_MODE24,modes), TOK("video/videomode_50hz",HSET_MODE50,modes),
	TOK("video/videomode_60hz",HSET_MODE60,modes), TOK("video/zapmode",HSET_ZAP,zap),
	PEP("vmpeg/0/pep_brightness",HSET_BRIGHTNESS,65535),
	PEP("vmpeg/0/pep_contrast",HSET_CONTRAST,65535),
	PEP("vmpeg/0/pep_hue",HSET_HUE,65535),
	PEP("vmpeg/0/pep_saturation",HSET_SATURATION,65535),
	PEP("vmpeg/0/pep_sharpness",HSET_SHARPNESS,65535),
	PEP("vmpeg/0/pep_auto_flesh",HSET_FLESH,3),
	PEP("vmpeg/0/pep_block_noise_reduction",HSET_NR,5),
	PEP("vmpeg/0/pep_mosquito_noise_reduction",HSET_DNR,5),
	PEP("vmpeg/0/pep_dynamic_contrast",HSET_DYNAMIC_CONTRAST,255),
	APPLY("vmpeg/0/pep_apply",HSET_PEP_APPLY),
	HEX("fb/dst_left",HSET_FB_LEFT,0,720,true), HEX("fb/dst_top",HSET_FB_TOP,0,576,true),
	HEX("fb/dst_width",HSET_FB_WIDTH,1,720,true), HEX("fb/dst_height",HSET_FB_HEIGHT,1,576,true),
	APPLY("fb/dst_apply",HSET_FB_APPLY),
};
static DEFINE_MUTEX(av_lock);
static struct hidvb_settings settings;
static struct hidvb_settings_report last_report;
static int fb_staged[4];
static int avs_hdmi, avs_analogue;

unsigned int hidvb_av_copy_edid(unsigned char *dest, unsigned int capacity)
{
	unsigned int length;
	mutex_lock(&av_lock);
	length = min_t(unsigned int, last_report.edid_length, capacity);
	memcpy(dest, last_report.edid, length);
	mutex_unlock(&av_lock);
	return length;
}

static int av_show(struct seq_file *seq, void *unused)
{
	const struct av_node *n = seq->private;
	const struct av_token *t;
	int value; unsigned i;
	(void)unused;
	mutex_lock(&av_lock);
	value = n->staged ? fb_staged[n->field-HSET_FB_LEFT] : settings.value[n->field];
	switch (n->format) {
	case AV_DEC: seq_printf(seq,"%d\n",value); break;
	case AV_HEX: seq_printf(seq,"%x\n",value); break;
	case AV_TOKEN:
		if (n->field==HSET_AVS_COLOR) {
			seq_printf(seq,"%s\n%s\n",avscolor[avs_hdmi].text,avscolor[avs_analogue].text); break;
		}
		if (n->field==HSET_AVL) { seq_printf(seq,"%s\n",value ? "passthrough" : "downmix"); break; }
		if (n->field==HSET_WSS) { seq_puts(seq,"auto(4:3_off)\n"); break; }
		for (t=n->tokens;t->text;t++) if (t->value==value) { seq_printf(seq,"%s\n",t->text); break; }
		break;
	case AV_TEXT: seq_printf(seq,"%s\n",n->text); break;
	case AV_EDID: seq_write(seq,last_report.edid,last_report.edid_length); break;
	case AV_STATUS:
		seq_printf(seq,"requested=%u reported=%u\n",settings.generation,last_report.generation);
		for (i=0;i<HSET_COUNT;i++) if (settings.active & (1ULL<<i))
			seq_printf(seq,"field=%u revision=%u complete=%u hardware=%u result=%d\n",i,settings.revision[i],
				!!(last_report.completed & (1ULL<<i)),!!(last_report.hardware & (1ULL<<i)),last_report.result[i]);
		break;
	default: break;
	}
	mutex_unlock(&av_lock);
	return 0;
}
static int av_open(struct inode *inode, struct file *file)
{
	return single_open(file,av_show,PDE_DATA(inode));
}
static ssize_t av_write(struct file *file, const char __user *user, size_t len, loff_t *position)
{
	const struct av_node *n = PDE_DATA(file_inode(file));
	const struct av_token *t;
	char buffer[80], *text;
	int value=0, ret=0, right, bottom; unsigned u, field=n->field;
	(void)position;
	if (n->format==AV_TEXT || n->format==AV_EDID || n->format==AV_STATUS) return -EIO;
	if (!len || len>=sizeof(buffer)) return -EINVAL;
	if (copy_from_user(buffer,user,len)) return -EFAULT;
	if (memchr(buffer,0,len)) return -EINVAL;
	buffer[len]=0; text=strim(buffer);
	if (n->tokens) {
		for (t=n->tokens;t->text && strcmp(text,t->text);t++) { }
		if (!t->text) return -EINVAL;
		value=t->value;
	} else if (n->format==AV_HEX || n->format==AV_WRITE_HEX) {
		/* negative numbers come as ffff... from C and with a sign from Python */
		if (*text=='-') ret=kstrtoint(text,16,&value);
		else { ret=kstrtouint(text,16,&u); value=(int)u; }
	} else ret=kstrtoint(text,10,&value);
	if (ret) return ret;
	if (!n->tokens && (value<n->min || value>n->max)) return -ERANGE;
	mutex_lock(&av_lock);
	if (field==HSET_AVS_COLOR) {
		if (value<3) avs_hdmi=value;
		else avs_analogue=value;
	}
	if (n->staged) {
		/* OEM applies each field immediately and stores margins, not a pending
		 * rectangle. Keep derived width/height consistent with the fixed grid. */
		right=720-fb_staged[0]-fb_staged[2]; bottom=576-fb_staged[1]-fb_staged[3];
		if ((field==HSET_FB_LEFT && value+right>=720) ||
		    (field==HSET_FB_TOP && value+bottom>=576)) { ret=-ERANGE; goto done; }
		fb_staged[field-HSET_FB_LEFT]=value;
		if (field==HSET_FB_LEFT) fb_staged[2]=720-value-right;
		if (field==HSET_FB_TOP) fb_staged[3]=576-value-bottom;
		if (field==HSET_FB_WIDTH && value+fb_staged[0]>720) fb_staged[2]=720-fb_staged[0];
		if (field==HSET_FB_HEIGHT && value+fb_staged[1]>576) fb_staged[3]=576-fb_staged[1];
		field=HSET_FB_APPLY; value=1;
	}
	if (field==HSET_FB_APPLY) {
		if (fb_staged[0]+fb_staged[2]>720 || fb_staged[1]+fb_staged[3]>576) { ret=-ERANGE; goto done; }
		for (u=0;u<4;u++) settings.value[HSET_FB_LEFT+u]=fb_staged[u];
	}
	settings.value[field]=value;
	if (!++settings.generation) ++settings.generation;
	settings.revision[field]=settings.generation;
	settings.active |= 1ULL<<field;
	last_report.completed &= ~(1ULL<<field);
	last_report.hardware &= ~(1ULL<<field);
	last_report.result[field]=-EINPROGRESS;
done:
	mutex_unlock(&av_lock);
	return ret ? ret : (ssize_t)len;
}
static const struct file_operations av_fops = {
	.owner=THIS_MODULE,.open=av_open,.read=seq_read,.write=av_write,.llseek=seq_lseek,.release=single_release,
};

long hidvb_av_ioctl(unsigned int command, unsigned long arg)
{
	struct hidvb_settings snapshot;
	struct hidvb_settings_report report;
	bool panel=false, active=false;
	if (command==HIDVB_GET_SETTINGS) {
		mutex_lock(&av_lock); snapshot=settings; mutex_unlock(&av_lock);
		return copy_to_user((void __user *)arg,&snapshot,sizeof(snapshot)) ? -EFAULT : 0;
	}
	if (command!=HIDVB_REPORT_SETTINGS) return -ENOIOCTLCMD;
	if (copy_from_user(&report,(void __user *)arg,sizeof(report))) return -EFAULT;
	if (report.version!=HIDVB_SETTINGS_VERSION || report.size!=sizeof(report) ||
	    report.edid_length>HIDVB_SETTINGS_EDID_MAX || (report.completed>>HSET_COUNT) ||
	    (report.hardware & ~report.completed)) return -EINVAL;
	mutex_lock(&av_lock);
	if (report.generation!=settings.generation) { mutex_unlock(&av_lock); return -ESTALE; }
	panel=(report.completed & (1ULL<<HSET_HDMI_OUTPUT)) && !report.result[HSET_HDMI_OUTPUT] &&
		(!(last_report.completed & (1ULL<<HSET_HDMI_OUTPUT)) || last_report.result[HSET_HDMI_OUTPUT]);
	active=!!settings.value[HSET_HDMI_OUTPUT];
	last_report=report;
	mutex_unlock(&av_lock);
	/* GPIO/frontpanel locks must never be nested under the settings mutex. */
	if (panel) hidvb_board_panel_active(active);
	return 0;
}

int hidvb_av_proc_create(struct proc_dir_entry *root, struct proc_dir_entry *video,
	struct proc_dir_entry *vmpeg0, struct proc_dir_entry *vmpeg1)
{
	struct proc_dir_entry *audio,*avs,*avs0,*denc,*denc0,*hdmi,*fb,*dir;
	const char *name; unsigned i;
	(void)vmpeg1;
	memset(&settings,0,sizeof(settings)); memset(&last_report,0,sizeof(last_report));
	settings.version=HIDVB_SETTINGS_VERSION; settings.size=sizeof(settings);
	avs_hdmi=0; avs_analogue=3;
	settings.value[HSET_ALPHA]=255; settings.value[HSET_ASPECT]=2;
	settings.value[HSET_POLICY]=3; settings.value[HSET_POLICY2]=2;
	settings.value[HSET_COLORSPACE]=-1; settings.value[HSET_HDR]=1;
	settings.value[HSET_HDMI_OUTPUT]=1; settings.value[HSET_MODE24]=7;
	settings.value[HSET_MODE50]=10; settings.value[HSET_MODE60]=11;
	for (i=HSET_BRIGHTNESS;i<=HSET_SHARPNESS;i++) settings.value[i]=0x8000;
	fb_staged[0]=fb_staged[1]=0; fb_staged[2]=720; fb_staged[3]=576;
	for (i=0;i<4;i++) settings.value[HSET_FB_LEFT+i]=fb_staged[i];
	audio=proc_mkdir("audio",root); avs=proc_mkdir("avs",root); denc=proc_mkdir("denc",root);
	hdmi=proc_mkdir("hdmi",root); fb=proc_mkdir("fb",root);
	if (!audio || !avs || !denc || !hdmi || !fb) return -ENOMEM;
	avs0=proc_mkdir("0",avs); denc0=proc_mkdir("0",denc);
	if (!avs0 || !denc0) return -ENOMEM;
	for (i=0;i<ARRAY_SIZE(nodes);i++) {
		name=strrchr(nodes[i].path,'/')+1;
		if (!strncmp(nodes[i].path,"audio/",6)) dir=audio;
		else if (!strncmp(nodes[i].path,"avs/",4)) dir=avs0;
		else if (!strncmp(nodes[i].path,"denc/",5)) dir=denc0;
		else if (!strncmp(nodes[i].path,"hdmi/",5)) dir=hdmi;
		else if (!strncmp(nodes[i].path,"video/",6)) dir=video;
		else if (!strncmp(nodes[i].path,"vmpeg/",6)) dir=vmpeg0;
		else dir=fb;
		if (!proc_create_data(name,0644,dir,&av_fops,(void *)&nodes[i])) return -ENOMEM;
	}
	return 0;
}
