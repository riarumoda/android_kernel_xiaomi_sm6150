/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef _OPLUS_IOLIMIT_H_
#define _OPLUS_IOLIMIT_H_

#include <linux/types.h>
#include <linux/kconfig.h>

#if IS_ENABLED(CONFIG_OPLUS_IOLIMIT)
void oplus_iolimit_account_write(size_t bytes);
#else
static inline void oplus_iolimit_account_write(size_t bytes)
{
}
#endif

#endif /* _OPLUS_IOLIMIT_H_ */
