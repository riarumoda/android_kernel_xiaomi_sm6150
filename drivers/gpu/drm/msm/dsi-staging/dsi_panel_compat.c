// SPDX-License-Identifier: GPL-2.0-only
/*
 * Stateful no-op sysfs compatibility nodes for Samsung userspace.
 */
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "dsi_panel_compat.h"

#define COMPAT_INT_ATTR(prefix, name, def) \
static int prefix##_##name = (def); \
static ssize_t prefix##_##name##_show(struct device *dev, \
		struct device_attribute *attr, char *buf) \
{ \
	return scnprintf(buf, PAGE_SIZE, "%d\n", prefix##_##name); \
} \
static ssize_t prefix##_##name##_store(struct device *dev, \
		struct device_attribute *attr, const char *buf, size_t count) \
{ \
	int val; \
	if (sscanf(buf, "%d", &val) == 1) \
		prefix##_##name = val; \
	return count; \
} \
static struct device_attribute prefix##_##name##_attr = \
	__ATTR(name, 0664, prefix##_##name##_show, prefix##_##name##_store)

#define COMPAT_INT_ENTRY(prefix, name) (&prefix##_##name##_attr.attr)

#define COMPAT_STR_ATTR(prefix, name, def) \
static char prefix##_##name[128] = (def); \
static ssize_t prefix##_##name##_show(struct device *dev, \
		struct device_attribute *attr, char *buf) \
{ \
	return scnprintf(buf, PAGE_SIZE, "%s\n", prefix##_##name); \
} \
static ssize_t prefix##_##name##_store(struct device *dev, \
		struct device_attribute *attr, const char *buf, size_t count) \
{ \
	char tmp[sizeof(prefix##_##name)]; \
	size_t len = min_t(size_t, count, sizeof(tmp) - 1); \
	char *val; \
	memcpy(tmp, buf, len); \
	tmp[len] = '\0'; \
	val = strim(tmp); \
	if (*val) \
		strlcpy(prefix##_##name, val, sizeof(prefix##_##name)); \
	return count; \
} \
static struct device_attribute prefix##_##name##_attr = \
	__ATTR(name, 0664, prefix##_##name##_show, prefix##_##name##_store)

#define COMPAT_STR_ENTRY(prefix, name) (&prefix##_##name##_attr.attr)

/* /sys/class/lcd/panel */
COMPAT_INT_ATTR(lcd_panel, adaptive_control, 0);
COMPAT_INT_ATTR(lcd_panel, alpm, 0);
COMPAT_INT_ATTR(lcd_panel, brt_avg, -1);
COMPAT_STR_ATTR(lcd_panel, cell_id, "0000000000");
COMPAT_INT_ATTR(lcd_panel, copr_roi, 0);
COMPAT_INT_ATTR(lcd_panel, display_on, 0);
COMPAT_INT_ATTR(lcd_panel, fp_green_circle, 0);
COMPAT_INT_ATTR(lcd_panel, hlpm_mode, 0);
COMPAT_INT_ATTR(lcd_panel, irc_mode, 0);
COMPAT_STR_ATTR(lcd_panel, lcd_type, "SDC_000000");
COMPAT_INT_ATTR(lcd_panel, local_hbm, 0);
COMPAT_INT_ATTR(lcd_panel, lux, 0);
COMPAT_INT_ATTR(lcd_panel, mask_brightness, 0);
COMPAT_INT_ATTR(lcd_panel, night_dim, 0);
COMPAT_INT_ATTR(lcd_panel, partial_disp, 0);
COMPAT_STR_ATTR(lcd_panel, poc, "0 0 00");
COMPAT_INT_ATTR(lcd_panel, vrr_lfd, 0);
COMPAT_STR_ATTR(lcd_panel, window_type, "00 00 00");

static struct attribute *lcd_panel_attrs[] = {
	COMPAT_INT_ENTRY(lcd_panel, adaptive_control),
	COMPAT_INT_ENTRY(lcd_panel, alpm),
	COMPAT_INT_ENTRY(lcd_panel, brt_avg),
	COMPAT_STR_ENTRY(lcd_panel, cell_id),
	COMPAT_INT_ENTRY(lcd_panel, copr_roi),
	COMPAT_INT_ENTRY(lcd_panel, display_on),
	COMPAT_INT_ENTRY(lcd_panel, fp_green_circle),
	COMPAT_INT_ENTRY(lcd_panel, hlpm_mode),
	COMPAT_INT_ENTRY(lcd_panel, irc_mode),
	COMPAT_STR_ENTRY(lcd_panel, lcd_type),
	COMPAT_INT_ENTRY(lcd_panel, local_hbm),
	COMPAT_INT_ENTRY(lcd_panel, lux),
	COMPAT_INT_ENTRY(lcd_panel, mask_brightness),
	COMPAT_INT_ENTRY(lcd_panel, night_dim),
	COMPAT_INT_ENTRY(lcd_panel, partial_disp),
	COMPAT_STR_ENTRY(lcd_panel, poc),
	COMPAT_INT_ENTRY(lcd_panel, vrr_lfd),
	COMPAT_STR_ENTRY(lcd_panel, window_type),
	NULL,
};

static const struct attribute_group lcd_panel_group = {
	.attrs = lcd_panel_attrs,
};

static const struct attribute_group *lcd_panel_groups[] = {
	&lcd_panel_group,
	NULL,
};

/* /sys/class/lcd/panel1 */
COMPAT_INT_ATTR(lcd_panel1, adaptive_control, 0);
COMPAT_INT_ATTR(lcd_panel1, alpm, 0);
COMPAT_INT_ATTR(lcd_panel1, brt_avg, -1);
COMPAT_STR_ATTR(lcd_panel1, cell_id, "0000000000");
COMPAT_INT_ATTR(lcd_panel1, display_on, 0);
COMPAT_INT_ATTR(lcd_panel1, irc_mode, 0);
COMPAT_INT_ATTR(lcd_panel1, lux, 0);
COMPAT_INT_ATTR(lcd_panel1, night_dim, 0);
COMPAT_INT_ATTR(lcd_panel1, vrr_lfd, 0);

static struct attribute *lcd_panel1_attrs[] = {
	COMPAT_INT_ENTRY(lcd_panel1, adaptive_control),
	COMPAT_INT_ENTRY(lcd_panel1, alpm),
	COMPAT_INT_ENTRY(lcd_panel1, brt_avg),
	COMPAT_STR_ENTRY(lcd_panel1, cell_id),
	COMPAT_INT_ENTRY(lcd_panel1, display_on),
	COMPAT_INT_ENTRY(lcd_panel1, irc_mode),
	COMPAT_INT_ENTRY(lcd_panel1, lux),
	COMPAT_INT_ENTRY(lcd_panel1, night_dim),
	COMPAT_INT_ENTRY(lcd_panel1, vrr_lfd),
	NULL,
};

static const struct attribute_group lcd_panel1_group = {
	.attrs = lcd_panel1_attrs,
};

static const struct attribute_group *lcd_panel1_groups[] = {
	&lcd_panel1_group,
	NULL,
};

/* /sys/class/mdnie/mdnie and /sys/class/mdnie/mdnie1 */
#define DEFINE_MDNIE_ATTRS(prefix, node) \
	COMPAT_INT_ATTR(prefix, mode, 0); \
	COMPAT_INT_ATTR(prefix, scenario, 0); \
	COMPAT_INT_ATTR(prefix, bypass, 0); \
	COMPAT_INT_ATTR(prefix, hdr, 0); \
	COMPAT_INT_ATTR(prefix, light_notification, 0); \
	COMPAT_INT_ATTR(prefix, extra_dim, 0); \
	COMPAT_INT_ATTR(prefix, vividness, 0); \
	COMPAT_STR_ATTR(prefix, accessibility, "0"); \
	COMPAT_STR_ATTR(prefix, whiteRGB, "0 0 0"); \
	COMPAT_STR_ATTR(prefix, color_lens, "0 0 0"); \
	COMPAT_STR_ATTR(prefix, night_mode, "0 0"); \
	static struct attribute *prefix##_attrs[] = { \
		COMPAT_INT_ENTRY(prefix, mode), \
		COMPAT_INT_ENTRY(prefix, scenario), \
		COMPAT_INT_ENTRY(prefix, bypass), \
		COMPAT_INT_ENTRY(prefix, hdr), \
		COMPAT_INT_ENTRY(prefix, light_notification), \
		COMPAT_INT_ENTRY(prefix, extra_dim), \
		COMPAT_INT_ENTRY(prefix, vividness), \
		COMPAT_STR_ENTRY(prefix, accessibility), \
		COMPAT_STR_ENTRY(prefix, whiteRGB), \
		COMPAT_STR_ENTRY(prefix, color_lens), \
		COMPAT_STR_ENTRY(prefix, night_mode), \
		NULL, \
	}; \
	static const struct attribute_group prefix##_group = { \
		.attrs = prefix##_attrs, \
	}; \
	static const struct attribute_group *prefix##_groups[] = { \
		&prefix##_group, \
		NULL, \
	}

DEFINE_MDNIE_ATTRS(mdnie, "mdnie");
DEFINE_MDNIE_ATTRS(mdnie1, "mdnie1");

/* /sys/class/dqe/dqe and /sys/class/dqe/dqe1 */
COMPAT_STR_ATTR(dqe, dqe_ver, "08000000");
COMPAT_INT_ATTR(dqe, dqe_tune_enabled, 0);

static struct attribute *dqe_attrs[] = {
	COMPAT_STR_ENTRY(dqe, dqe_ver),
	COMPAT_INT_ENTRY(dqe, dqe_tune_enabled),
	NULL,
};

static const struct attribute_group dqe_group = {
	.attrs = dqe_attrs,
};

static const struct attribute_group *dqe_groups[] = {
	&dqe_group,
	NULL,
};

/* /sys/class/display/display_ctrl */
COMPAT_INT_ATTR(display, lhbm_mode_set, 0);

static struct attribute *display_ctrl_attrs[] = {
	COMPAT_INT_ENTRY(display, lhbm_mode_set),
	NULL,
};

static const struct attribute_group display_ctrl_group = {
	.attrs = display_ctrl_attrs,
};

static const struct attribute_group *display_ctrl_groups[] = {
	&display_ctrl_group,
	NULL,
};

static struct class *lcd_class;
static struct class *mdnie_class;
static struct class *dqe_class;
static struct class *display_class;
static struct device *lcd_panel_dev;
static struct device *lcd_panel1_dev;
static struct device *mdnie_dev;
static struct device *mdnie1_dev;
static struct device *dqe_dev;
static struct device *dqe1_dev;
static struct device *display_ctrl_dev;
static DEFINE_MUTEX(sammy_compat_lock);
static int sammy_compat_users;

static void dsi_panel_sammy_compat_destroy(void)
{
	if (lcd_panel_dev) {
		device_unregister(lcd_panel_dev);
		lcd_panel_dev = NULL;
	}
	if (lcd_panel1_dev) {
		device_unregister(lcd_panel1_dev);
		lcd_panel1_dev = NULL;
	}
	if (mdnie_dev) {
		device_unregister(mdnie_dev);
		mdnie_dev = NULL;
	}
	if (mdnie1_dev) {
		device_unregister(mdnie1_dev);
		mdnie1_dev = NULL;
	}
	if (dqe_dev) {
		device_unregister(dqe_dev);
		dqe_dev = NULL;
	}
	if (dqe1_dev) {
		device_unregister(dqe1_dev);
		dqe1_dev = NULL;
	}
	if (display_ctrl_dev) {
		device_unregister(display_ctrl_dev);
		display_ctrl_dev = NULL;
	}

	if (lcd_class) {
		class_destroy(lcd_class);
		lcd_class = NULL;
	}
	if (mdnie_class) {
		class_destroy(mdnie_class);
		mdnie_class = NULL;
	}
	if (dqe_class) {
		class_destroy(dqe_class);
		dqe_class = NULL;
	}
	if (display_class) {
		class_destroy(display_class);
		display_class = NULL;
	}
}

static int dsi_panel_sammy_compat_create(void)
{
	int rc;

	lcd_class = class_create(THIS_MODULE, "lcd");
	if (IS_ERR(lcd_class)) {
		rc = PTR_ERR(lcd_class);
		lcd_class = NULL;
		goto err;
	}
	mdnie_class = class_create(THIS_MODULE, "mdnie");
	if (IS_ERR(mdnie_class)) {
		rc = PTR_ERR(mdnie_class);
		mdnie_class = NULL;
		goto err;
	}
	dqe_class = class_create(THIS_MODULE, "dqe");
	if (IS_ERR(dqe_class)) {
		rc = PTR_ERR(dqe_class);
		dqe_class = NULL;
		goto err;
	}
	display_class = class_create(THIS_MODULE, "display");
	if (IS_ERR(display_class)) {
		rc = PTR_ERR(display_class);
		display_class = NULL;
		goto err;
	}

	lcd_panel_dev = device_create_with_groups(lcd_class, NULL, 0, NULL,
			lcd_panel_groups, "panel");
	if (IS_ERR(lcd_panel_dev)) {
		rc = PTR_ERR(lcd_panel_dev);
		lcd_panel_dev = NULL;
		goto err;
	}
	lcd_panel1_dev = device_create_with_groups(lcd_class, NULL, 0, NULL,
			lcd_panel1_groups, "panel1");
	if (IS_ERR(lcd_panel1_dev)) {
		rc = PTR_ERR(lcd_panel1_dev);
		lcd_panel1_dev = NULL;
		goto err;
	}
	mdnie_dev = device_create_with_groups(mdnie_class, NULL, 0, NULL,
			mdnie_groups, "mdnie");
	if (IS_ERR(mdnie_dev)) {
		rc = PTR_ERR(mdnie_dev);
		mdnie_dev = NULL;
		goto err;
	}
	mdnie1_dev = device_create_with_groups(mdnie_class, NULL, 0, NULL,
			mdnie1_groups, "mdnie1");
	if (IS_ERR(mdnie1_dev)) {
		rc = PTR_ERR(mdnie1_dev);
		mdnie1_dev = NULL;
		goto err;
	}
	dqe_dev = device_create_with_groups(dqe_class, NULL, 0, NULL,
			dqe_groups, "dqe");
	if (IS_ERR(dqe_dev)) {
		rc = PTR_ERR(dqe_dev);
		dqe_dev = NULL;
		goto err;
	}
	dqe1_dev = device_create_with_groups(dqe_class, NULL, 0, NULL,
			dqe_groups, "dqe1");
	if (IS_ERR(dqe1_dev)) {
		rc = PTR_ERR(dqe1_dev);
		dqe1_dev = NULL;
		goto err;
	}
	display_ctrl_dev = device_create_with_groups(display_class, NULL, 0, NULL,
			display_ctrl_groups, "display_ctrl");
	if (IS_ERR(display_ctrl_dev)) {
		rc = PTR_ERR(display_ctrl_dev);
		display_ctrl_dev = NULL;
		goto err;
	}

	return 0;

err:
	dsi_panel_sammy_compat_destroy();
	return rc;
}

int dsi_panel_sammy_compat_init(void)
{
	int rc;

	mutex_lock(&sammy_compat_lock);
	if (sammy_compat_users) {
		sammy_compat_users++;
		mutex_unlock(&sammy_compat_lock);
		return 0;
	}

	rc = dsi_panel_sammy_compat_create();
	if (rc) {
		mutex_unlock(&sammy_compat_lock);
		return rc;
	}

	sammy_compat_users = 1;
	mutex_unlock(&sammy_compat_lock);
	return 0;
}

void dsi_panel_sammy_compat_deinit(void)
{
	mutex_lock(&sammy_compat_lock);
	if (sammy_compat_users <= 0) {
		mutex_unlock(&sammy_compat_lock);
		return;
	}

	if (--sammy_compat_users == 0)
		dsi_panel_sammy_compat_destroy();

	mutex_unlock(&sammy_compat_lock);
}
