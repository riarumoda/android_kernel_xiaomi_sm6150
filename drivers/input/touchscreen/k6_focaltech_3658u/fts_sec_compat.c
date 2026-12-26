// SPDX-License-Identifier: GPL-2.0-only
/*
 * Samsung sysfs compatibility glue for FocalTech K6 touch and proximity.
 */
#include <linux/errno.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

#include "../sec_compat.h"
#include "focaltech_core.h"
#include "fts_sec_compat.h"

struct fts_sec_compat_ctx {
	struct sec_compat_client client;
	struct fts_ts_data *ts_data;
	struct work_struct work;
	spinlock_t lock;
	unsigned int pending;
	unsigned int resume_dirty;
};

static DEFINE_MUTEX(fts_sec_compat_init_lock);
static struct fts_sec_compat_ctx fts_sec_ctx;

static bool fts_sec_suspended(struct fts_ts_data *ts_data)
{
#if defined(CONFIG_PM) && FTS_PATCH_COMERR_PM
	if (ts_data->pm_suspend)
		return true;
#endif
	return ts_data->suspended;
}

static void fts_sec_mark_resume_dirty(unsigned int changes)
{
	unsigned long flags;

	spin_lock_irqsave(&fts_sec_ctx.lock, flags);
	fts_sec_ctx.resume_dirty |= changes;
	spin_unlock_irqrestore(&fts_sec_ctx.lock, flags);
}

static int fts_sec_write_glove(struct fts_ts_data *ts_data, bool enable)
{
	int ret;

	ts_data->glove_mode = enable ? ENABLE : DISABLE;
	ret = fts_write_reg(FTS_REG_GLOVE_MODE_EN, enable ? 0x01 : 0x00);
	if (ret < 0)
		FTS_ERROR("set glove mode %d failed: %d", enable, ret);

	return ret;
}

static void fts_sec_compat_work(struct work_struct *work)
{
	struct fts_sec_compat_ctx *ctx =
		container_of(work, struct fts_sec_compat_ctx, work);
	struct fts_ts_data *ts_data;
	unsigned long flags;
	unsigned int changes;
	bool glove_mode;
	int low_sensitivity_mode;

	spin_lock_irqsave(&ctx->lock, flags);
	ts_data = ctx->ts_data;
	changes = ctx->pending;
	ctx->pending = 0;
	spin_unlock_irqrestore(&ctx->lock, flags);

	if (!ts_data || !changes)
		return;

	if (changes & SEC_COMPAT_CHANGE_GLOVE) {
		sec_compat_get_modes(&glove_mode, &low_sensitivity_mode);
		ts_data->glove_mode = glove_mode ? ENABLE : DISABLE;
		if (fts_sec_suspended(ts_data))
			fts_sec_mark_resume_dirty(SEC_COMPAT_CHANGE_GLOVE);
		else
			fts_sec_write_glove(ts_data, glove_mode);
	}

	if (changes & SEC_COMPAT_CHANGE_LOW_SENS) {
		if (fts_sec_suspended(ts_data))
			fts_sec_mark_resume_dirty(SEC_COMPAT_CHANGE_LOW_SENS);
		else
			fts_update_gamemode_data(ts_data);
	}

	if (changes & SEC_COMPAT_CHANGE_PROXIMITY) {
		if (fts_sec_suspended(ts_data))
			fts_sec_mark_resume_dirty(SEC_COMPAT_CHANGE_PROXIMITY);
		else
			fts_palm_sensor_sync(ts_data);
	}
}

static void fts_sec_notify(void *data, unsigned int changes)
{
	struct fts_ts_data *ts_data = data;
	unsigned long flags;

	if (!ts_data)
		return;

	spin_lock_irqsave(&fts_sec_ctx.lock, flags);
	fts_sec_ctx.pending |= changes;
	spin_unlock_irqrestore(&fts_sec_ctx.lock, flags);

	if (ts_data->ts_workqueue)
		queue_work(ts_data->ts_workqueue, &fts_sec_ctx.work);
}

static const struct sec_compat_ops fts_sec_ops = {
	.notify = fts_sec_notify,
};

int fts_sec_compat_init(struct fts_ts_data *ts_data)
{
	int ret;

	if (!ts_data)
		return -EINVAL;

	mutex_lock(&fts_sec_compat_init_lock);
	if (fts_sec_ctx.client.registered) {
		mutex_unlock(&fts_sec_compat_init_lock);
		return 0;
	}

	spin_lock_init(&fts_sec_ctx.lock);
	fts_sec_ctx.ts_data = ts_data;
	fts_sec_ctx.pending = 0;
	fts_sec_ctx.resume_dirty = 0;
	INIT_WORK(&fts_sec_ctx.work, fts_sec_compat_work);

	ret = sec_compat_register(&fts_sec_ctx.client, &fts_sec_ops,
				  ts_data);
	if (ret) {
		spin_lock(&fts_sec_ctx.lock);
		fts_sec_ctx.ts_data = NULL;
		spin_unlock(&fts_sec_ctx.lock);
	}
	mutex_unlock(&fts_sec_compat_init_lock);

	return ret;
}

void fts_sec_compat_deinit(struct fts_ts_data *ts_data)
{
	mutex_lock(&fts_sec_compat_init_lock);
	sec_compat_unregister(&fts_sec_ctx.client);
	cancel_work_sync(&fts_sec_ctx.work);
	spin_lock(&fts_sec_ctx.lock);
	fts_sec_ctx.ts_data = NULL;
	fts_sec_ctx.pending = 0;
	fts_sec_ctx.resume_dirty = 0;
	spin_unlock(&fts_sec_ctx.lock);
	mutex_unlock(&fts_sec_compat_init_lock);
}

bool fts_sec_compat_proximity_poll(void)
{
	return sec_compat_proximity_poll();
}

void fts_sec_compat_update_proximity(bool near)
{
	sec_compat_update_proximity(near);
}

void fts_sec_compat_resume(struct fts_ts_data *ts_data)
{
	bool glove_mode;
	int low_sensitivity_mode;
	unsigned long flags;
	unsigned int dirty;

	if (!ts_data || fts_sec_suspended(ts_data))
		return;

	spin_lock_irqsave(&fts_sec_ctx.lock, flags);
	dirty = fts_sec_ctx.resume_dirty;
	fts_sec_ctx.resume_dirty = 0;
	spin_unlock_irqrestore(&fts_sec_ctx.lock, flags);

	sec_compat_get_modes(&glove_mode, &low_sensitivity_mode);

	if (dirty & SEC_COMPAT_CHANGE_GLOVE)
		fts_sec_write_glove(ts_data, glove_mode);

	if (low_sensitivity_mode ||
	    (dirty & SEC_COMPAT_CHANGE_LOW_SENS))
		fts_update_gamemode_data(ts_data);

	if (dirty & SEC_COMPAT_CHANGE_PROXIMITY)
		fts_palm_sensor_sync(ts_data);
}
