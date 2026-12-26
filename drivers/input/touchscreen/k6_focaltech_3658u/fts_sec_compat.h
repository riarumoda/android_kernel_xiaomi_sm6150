/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _FTS_SEC_COMPAT_H
#define _FTS_SEC_COMPAT_H

#include <linux/types.h>

struct fts_ts_data;

int fts_sec_compat_init(struct fts_ts_data *ts_data);
void fts_sec_compat_deinit(struct fts_ts_data *ts_data);
bool fts_sec_compat_proximity_poll(void);
void fts_sec_compat_update_proximity(bool near);
void fts_sec_compat_resume(struct fts_ts_data *ts_data);

#endif /* _FTS_SEC_COMPAT_H */
