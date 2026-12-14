// SPDX-License-Identifier: GPL-2.0-only
#include <sound/soc.h>
#include "q6voice-common.h"

static int voice_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct soc_mixer_control *mc = (void *)k->private_value;

	return voice_control(mc->reg, mc->shift, &u->value.integer.value[0], false);
}

static int voice_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct soc_mixer_control *mc = (void *)k->private_value;

	return voice_control(mc->reg, mc->shift, &u->value.integer.value[0], true);
}

static int vsid_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct soc_enum *e = (void *)k->private_value;
	long value = 0;

	voice_control(e->reg, VSID, &value, false);
	u->value.enumerated.item[0] = value;
	return 0;
}

static int vsid_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct soc_enum *e = (void *)k->private_value;
	long value = u->value.enumerated.item[0];

	return voice_control(e->reg, VSID, &value, true);
}

static const struct soc_enum vsid_enum[] = {
	SOC_ENUM_SINGLE(0, 0, ARRAY_SIZE(vsids), vsids),
	SOC_ENUM_SINGLE(1, 0, ARRAY_SIZE(vsids), vsids),
};

#define VOICE_CTLS(name, id) \
	SOC_ENUM_EXT(name " VSID", vsid_enum[id], vsid_get, vsid_put), \
	SOC_SINGLE_EXT(name " Rx Volume", id, VOLUME, 5, 0, voice_get, voice_put), \
	SOC_SINGLE_EXT(name " Tx Mute", id, TX_MUTE, 1, 0, voice_get, voice_put), \
	SOC_SINGLE_EXT(name " Rx Mute", id, RX_MUTE, 1, 0, voice_get, voice_put), \
	SOC_SINGLE_EXT(name " Hold", id, HOLD, 1, 0, voice_get, voice_put)

static const struct snd_kcontrol_new controls[] = {
	VOICE_CTLS("VoiceMMode1", 0),
	VOICE_CTLS("VoiceMMode2", 1),
};

static const struct snd_pcm_hardware hostless_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_8000 | SNDRV_PCM_RATE_16000 | SNDRV_PCM_RATE_48000,
	.rate_min = 8000, .rate_max = 48000,
	.channels_min = 1, .channels_max = 2,
	.buffer_bytes_max = 65536,
	.period_bytes_min = 64, .period_bytes_max = 16384,
	.periods_min = 2, .periods_max = 16,
};

static int startup(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	return snd_soc_set_runtime_hwparams(sub, &hostless_hw);
}

static int prepare(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	/* No host samples to queue before SNDRV_PCM_IOCTL_START. */
	sub->runtime->stop_threshold = sub->runtime->boundary;
	return voice_prepare(dai->id, sub->stream);
}

static void shutdown(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	voice_shutdown(dai->id, sub->stream);
}

static int hw_free(struct snd_pcm_substream *sub, struct snd_soc_dai *dai)
{
	shutdown(sub, dai);
	return 0;
}

static const struct snd_soc_dai_ops voice_ops = {
	.startup = startup,
	.prepare = prepare,
	.hw_free = hw_free,
	.shutdown = shutdown,
};

#define VOICE_STREAM(label) { \
	.stream_name = label, .channels_min = 1, .channels_max = 2, \
	.rates = SNDRV_PCM_RATE_8000 | SNDRV_PCM_RATE_16000 | SNDRV_PCM_RATE_48000, \
	.formats = SNDRV_PCM_FMTBIT_S16_LE, \
}

static struct snd_soc_dai_driver voice_dais[] = {
	{
		.name = "VoiceMMode1", .id = 0, .ops = &voice_ops,
		.playback = VOICE_STREAM("VoiceMMode1_DL"),
		.capture = VOICE_STREAM("VoiceMMode1_UL"),
	}, {
		.name = "VoiceMMode2", .id = 1, .ops = &voice_ops,
		.playback = VOICE_STREAM("VoiceMMode2_DL"),
		.capture = VOICE_STREAM("VoiceMMode2_UL"),
	},
};

static int hostless_copy(struct snd_soc_component *component, struct snd_pcm_substream *sub,
			 int channel, unsigned long pos, struct iov_iter *iter, unsigned long bytes)
{
	return -ENXIO;
}

static const struct snd_soc_component_driver voice_component = {
	.name = "q6voice-dai",
	.controls = controls,
	.num_controls = ARRAY_SIZE(controls),
	.copy = hostless_copy,
};

static int voice_dai_probe(struct platform_device *pdev)
{
	return devm_snd_soc_register_component(&pdev->dev, &voice_component, voice_dais,
					       ARRAY_SIZE(voice_dais));
}

static const struct of_device_id voice_dai_ids[] = {
	{ .compatible = "qcom,q6voice-dais" },
	{}
};
MODULE_DEVICE_TABLE(of, voice_dai_ids);

struct platform_driver voice_dai_driver = {
	.driver = { .name = "q6voice-dai", .of_match_table = voice_dai_ids },
	.probe = voice_dai_probe,
};
