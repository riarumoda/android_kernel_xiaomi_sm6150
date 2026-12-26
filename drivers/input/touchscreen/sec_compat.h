/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _TOUCHSCREEN_SEC_COMPAT_H
#define _TOUCHSCREEN_SEC_COMPAT_H

#include <linux/list.h>
#include <linux/types.h>

#define SEC_COMPAT_CHANGE_GLOVE		BIT(0)
#define SEC_COMPAT_CHANGE_LOW_SENS	BIT(1)
#define SEC_COMPAT_CHANGE_PROXIMITY	BIT(2)

struct sec_compat_ops {
	void (*notify)(void *data, unsigned int changes);
};

struct sec_compat_client {
	struct list_head node;
	const struct sec_compat_ops *ops;
	void *data;
	bool registered;
};

int sec_compat_register(struct sec_compat_client *client,
			const struct sec_compat_ops *ops, void *data);
void sec_compat_unregister(struct sec_compat_client *client);
bool sec_compat_proximity_poll(void);
void sec_compat_update_proximity(bool near);
void sec_compat_get_modes(bool *glove_mode, int *low_sensitivity_mode);

#endif /* _TOUCHSCREEN_SEC_COMPAT_H */
