// SPDX-License-Identifier: GPL-2.0-only
/*
 * Samsung sysfs compatibility glue for Goodix touch and proximity.
 */
#include "../sec_compat.h"
#include "goodix_ts_core.h"
#include "goodix_ts_sec_compat.h"

static struct sec_compat_client goodix_sec_client;

static void goodix_sec_notify(void *data, unsigned int changes)
{
#ifdef CONFIG_TOUCHSCREEN_XIAOMI_TOUCHFEATURE
	struct goodix_ts_core *core = data;

	if (!core)
		return;

	if (changes & (SEC_COMPAT_CHANGE_GLOVE |
		       SEC_COMPAT_CHANGE_LOW_SENS)) {
		if (core->touch_feature_wq)
			queue_work(core->touch_feature_wq,
				   &core->cmd_update_work);
	}
#endif
}

static const struct sec_compat_ops goodix_sec_ops = {
	.notify = goodix_sec_notify,
};

int goodix_sec_compat_init(struct goodix_ts_core *core)
{
	return sec_compat_register(&goodix_sec_client, &goodix_sec_ops,
				   core);
}

void goodix_sec_compat_deinit(struct goodix_ts_core *core)
{
	sec_compat_unregister(&goodix_sec_client);
}

bool goodix_sec_compat_proximity_poll(void)
{
	return sec_compat_proximity_poll();
}

void goodix_sec_compat_update_proximity(bool near)
{
	sec_compat_update_proximity(near);
}

bool goodix_sec_compat_apply_game_params(u8 *param0, u8 *param1)
{
	bool glove_mode;
	int low_sensitivity_mode;
	u8 tap, follow, aim;

	if (!param0 || !param1)
		return false;

	sec_compat_get_modes(&glove_mode, &low_sensitivity_mode);
	if (!low_sensitivity_mode && !glove_mode)
		return false;

	tap = *param0 & 0x7;
	follow = (*param0 >> 3) & 0x7;
	aim = (*param1 >> 3) & 0x7;

	if (low_sensitivity_mode) {
		u8 cap = 4 - low_sensitivity_mode;

		tap = min(tap, cap);
		follow = min(follow, cap);
		aim = min(aim, cap);
	} else if (glove_mode) {
		tap = 4;
		follow = 4;
		aim = 4;
	}

	*param0 = (*param0 & ~0x3f) | (tap & 0x7) | ((follow & 0x7) << 3);
	*param1 = (*param1 & ~0x38) | ((aim & 0x7) << 3);

	return true;
}
