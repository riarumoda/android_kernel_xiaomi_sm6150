/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _GOODIX_TS_SEC_COMPAT_H
#define _GOODIX_TS_SEC_COMPAT_H

#include <linux/types.h>

struct goodix_ts_core;

int goodix_sec_compat_init(struct goodix_ts_core *core);
void goodix_sec_compat_deinit(struct goodix_ts_core *core);
bool goodix_sec_compat_proximity_poll(void);
void goodix_sec_compat_update_proximity(bool near);
bool goodix_sec_compat_apply_game_params(u8 *param0, u8 *param1);

#endif /* _GOODIX_TS_SEC_COMPAT_H */
