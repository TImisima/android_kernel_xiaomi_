// SPDX-License-Identifier: GPL-2.0-only
#include <linux/mhi.h>
#include "q6voice-common.h"
#include "q6afe.h"

const char * const vsids[] = {
	"11C05000", "11DC5000", "10C01000", "10DC1000",
	"10C02000", "10002000", "10803000",
};

static const u16 source_ports[] = { 6, 7, 0, 3, 2, 5, 4 };
static struct voice_session sessions[] = {
	{ .be = { -1, -1 }, .control = { [VOLUME] = 5 } },
	{ .be = { -1, -1 }, .control = { [VSID] = 1, [VOLUME] = 5 } },
};

static void destroy(struct voice_session *s, enum voice_service svc)
{
	if (s->handle[svc])
		voice_cmd(s, svc, APRV2_IBASIC_CMD_DESTROY_SESSION);
}

/* Called once per successful vote, including partial startup failures. */
static void stop(struct voice_session *s, bool reset)
{
	if (!reset) {
		if (s->running)
			voice_cmd(s, MVM, VSS_IMVM_CMD_STOP_VOICE);
		if (s->proc_attached)
			q6mvm_attach(s, CVP, false);
		if (s->enabled)
			voice_cmd(s, CVP, VSS_IVOCPROC_CMD_DISABLE);
		destroy(s, CVP);
		destroy(s, CVS);
		destroy(s, MVM);
	}
	memset(s->handle, 0, sizeof(s->handle));
	s->running = false;
	s->enabled = false;
	s->paused = false;
	s->proc_attached = false;
	voice_vote_put();
}

void voice_stop_all(bool reset)
{
	int i;

	lockdep_assert_held(&voice_lock);
	for (i = 0; i < ARRAY_SIZE(sessions); i++) {
		if (sessions[i].running)
			stop(&sessions[i], reset);
		sessions[i].prepared = 0;
		if (reset)
			sessions[i].be[0] = sessions[i].be[1] = -1;
	}
}

static int apply(struct voice_session *s, int index, unsigned int value)
{
	switch (index) {
	case VOLUME:
		return q6cvp_volume(s, value);
	case TX_MUTE:
	case RX_MUTE:
		return voice_mute(s, index == RX_MUTE, value);
	case HOLD:
		return voice_cmd(s, MVM, value ? VSS_IMVM_CMD_STANDBY_VOICE :
						VSS_IMVM_CMD_START_VOICE);
	default:
		return -EBUSY;
	}
}

static int start(struct voice_session *s)
{
	int ret;

	if (q6afe_get_port_id(s->be[0]) < 0 || q6afe_get_port_id(s->be[1]) < 0)
		return -EINVAL;
	if (!voice_dev[CVS] || !voice_dev[CVP])
		return -ENODEV;
	s->port = source_ports[s->control[VSID]];
	for (int i = 0; i < ARRAY_SIZE(sessions); i++)
		if (sessions[i].running && sessions[i].port == s->port)
			return -EBUSY;
	ret = voice_vote_get();
	if (ret)
		return ret;
	ret = q6mvm_version(s);
	if (ret)
		goto fail;
	ret = voice_passive(s, MVM, VSS_IMVM_CMD_CREATE_PASSIVE_CONTROL_SESSION);
	if (ret)
		goto fail;
	ret = voice_passive(s, CVS, VSS_ISTREAM_CMD_CREATE_PASSIVE_CONTROL_SESSION);
	if (ret)
		goto fail;
	/* Modem owns stream attachment on passive sessions; enable dual control. */
	ret = q6mvm_dual_control(s, true);
	if (ret)
		goto fail;
	ret = q6cvp_configure(s, true);
	if (ret)
		goto fail;
	ret = voice_cmd(s, CVP, VSS_IVOCPROC_CMD_ENABLE);
	if (ret)
		goto fail;
	s->enabled = true;
	ret = q6mvm_attach(s, CVP, true);
	if (ret)
		goto fail;
	s->proc_attached = true;
	/* Match stock voc_start_voice_call: apply volume & TX mute before START_VOICE. */
	apply(s, VOLUME, s->control[VOLUME]);
	ret = apply(s, TX_MUTE, s->control[TX_MUTE]);
	if (ret)
		goto fail;
	ret = voice_cmd(s, MVM, VSS_IMVM_CMD_START_VOICE);
	if (ret)
		goto fail;
	s->running = true;
	if (s->control[RX_MUTE])
		ret = apply(s, RX_MUTE, 1);
	if (!ret && s->control[HOLD])
		ret = apply(s, HOLD, 1);
	if (!ret)
		return 0;
fail:
	stop(s, false);
	return ret;
}

int voice_prepare(int path, int stream)
{
	struct voice_session *s = &sessions[path];
	int ret = 0;

	guard(mutex)(&voice_lock);
	s->prepared |= BIT(stream);
	if (s->prepared == (BIT(0) | BIT(1)) && !s->running)
		ret = start(s);
	if (ret)
		s->prepared &= ~BIT(stream);
	return ret;
}

void voice_shutdown(int path, int stream)
{
	struct voice_session *s = &sessions[path];

	guard(mutex)(&voice_lock);
	s->prepared &= ~BIT(stream);
	if (s->running)
		stop(s, false);
}

int voice_control(int path, int index, long *value, bool write)
{
	struct voice_session *s = &sessions[path];
	static const unsigned int maxima[] = { ARRAY_SIZE(vsids) - 1, 5, 1, 1, 1 };
	int ret;

	guard(mutex)(&voice_lock);
	if (!write) {
		*value = s->control[index];
		return 0;
	}
	if (*value < 0 || *value > maxima[index])
		return -EINVAL;
	if (*value == s->control[index])
		return 0;
	if (s->running) {
		if (s->paused)
			return -EBUSY;
		ret = apply(s, index, *value);
		if (ret)
			return ret;
	}
	s->control[index] = *value;
	return 1;
}

int q6voice_get_port(unsigned int path, int stream)
{
	if (path >= ARRAY_SIZE(sessions) || (unsigned int)stream > 1)
		return -EINVAL;
	guard(mutex)(&voice_lock);
	return sessions[path].be[stream];
}
EXPORT_SYMBOL_GPL(q6voice_get_port);

/* Disconnect before powering down the old BE. Reconnect only after DPCM
 * has prepared the replacement, so SET_DEVICE always sees a live port.
 */
int q6voice_set_port(unsigned int path, int stream, int be)
{
	struct voice_session *s;
	int ret;

	if (path >= ARRAY_SIZE(sessions) || (unsigned int)stream > 1 ||
	    (be != -1 && q6afe_get_port_id(be) < 0))
		return -EINVAL;
	guard(mutex)(&voice_lock);
	s = &sessions[path];
	if (s->be[stream] == be)
		return 0;
	if (s->be[stream] >= 0 && be >= 0)
		return -EBUSY;
	if (s->running && !s->paused) {
		ret = voice_cmd(s, MVM, VSS_IMVM_CMD_PAUSE_VOICE);
		if (ret)
			return ret;
		s->paused = true;
		ret = voice_cmd(s, CVP, VSS_IVOCPROC_CMD_DISABLE);
		if (ret)
			goto fail;
		s->enabled = false;
	}
	s->be[stream] = be;
	if (s->paused && s->be[0] >= 0 && s->be[1] >= 0) {
		ret = q6cvp_configure(s, false);
		if (!ret)
			ret = voice_cmd(s, CVP, VSS_IVOCPROC_CMD_ENABLE);
		if (ret)
			goto undo;
		s->enabled = true;
		ret = apply(s, HOLD, s->control[HOLD]);
		if (ret)
			goto undo;
		s->paused = false;
	}
	return 1;
undo:
	s->be[stream] = -1;
fail:
	stop(s, false);
	return ret;
}
EXPORT_SYMBOL_GPL(q6voice_set_port);

static struct apr_driver * const services[] = {
	&q6cvs_driver, &q6cvp_driver, &q6mvm_driver,
};

static void unregister_voice(int count)
{
	while (count)
		apr_driver_unregister(services[--count]);
	mhi_driver_unregister(&voice_mhi_driver);
	platform_driver_unregister(&voice_dai_driver);
	voice_cancel_work();
}

static int __init voice_init(void)
{
	int ret, i;

	ret = platform_driver_register(&voice_dai_driver);
	if (ret)
		return ret;
	ret = mhi_driver_register(&voice_mhi_driver);
	if (ret) {
		platform_driver_unregister(&voice_dai_driver);
		return ret;
	}
	for (i = 0; i < ARRAY_SIZE(services); i++) {
		ret = apr_driver_register(services[i]);
		if (ret) {
			unregister_voice(i);
			return ret;
		}
	}
	return 0;
}
module_init(voice_init);

static void __exit voice_exit(void)
{
	unregister_voice(ARRAY_SIZE(services));
}
module_exit(voice_exit);

MODULE_DESCRIPTION("Qualcomm QDSP6 cellular voice and SDX55M mailbox");
MODULE_LICENSE("GPL");
