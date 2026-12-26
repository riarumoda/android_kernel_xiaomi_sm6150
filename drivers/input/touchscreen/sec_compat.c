// SPDX-License-Identifier: GPL-2.0-only
/*
 * Shared Samsung sysfs compatibility for touch and proximity drivers.
 */
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/us_prox.h>

#include "sec_compat.h"

#define SEC_CMD_STR_LEN			256
#define SEC_CMD_RESULT_STR_LEN		512
#define SEC_CMD_PARAM_NUM		8

enum sec_cmd_status {
	SEC_CMD_STATUS_WAITING = 0,
	SEC_CMD_STATUS_RUNNING,
	SEC_CMD_STATUS_OK,
	SEC_CMD_STATUS_FAIL,
	SEC_CMD_STATUS_EXPAND,
	SEC_CMD_STATUS_NOT_APPLICABLE,
};

struct sec_compat_state {
	int glove_mode;
	int low_sensitivity_mode;
	int pocket_mode;
	int low_power_sensitivity;
	bool proximity_valid;
	bool proximity_near;
	bool pocket_written;
	int pocket_prox;
	int check_far_state;
	char cmd[SEC_CMD_STR_LEN];
	int cmd_param[SEC_CMD_PARAM_NUM];
	char cmd_result[SEC_CMD_RESULT_STR_LEN];
	u8 cmd_state;
	bool cmd_running;
};

static DEFINE_MUTEX(sec_compat_lock);
static DEFINE_MUTEX(sec_state_lock);

static struct sec_compat_state sec_state;
static LIST_HEAD(sec_clients);
static int sec_compat_users;

static struct class *sec_class;
static struct device *sec_tsp_dev;
static struct class *sensors_class;
static struct device *sensors_prox_dev;

static const char * const sec_cmd_list =
	"glove_mode\n"
	"low_sensitivity_mode_enable\n"
	"pocket_mode_enable\n";

static void sec_notify_clients_locked(unsigned int changes)
{
	struct sec_compat_client *client;

	if (!changes)
		return;

	list_for_each_entry(client, &sec_clients, node) {
		if (client->ops && client->ops->notify)
			client->ops->notify(client->data, changes);
	}
}

static void sec_set_default_result(void)
{
	memset(sec_state.cmd_result, 0, sizeof(sec_state.cmd_result));
	scnprintf(sec_state.cmd_result, sizeof(sec_state.cmd_result),
		  "%s:", sec_state.cmd);
}

static void sec_append_result(const char *s)
{
	strlcat(sec_state.cmd_result, s, sizeof(sec_state.cmd_result));
}

static void sec_set_not_supported(void)
{
	sec_set_default_result();
	sec_append_result("NA");
	sec_state.cmd_state = SEC_CMD_STATUS_NOT_APPLICABLE;
}

static int sec_parse_params(const char *raw, size_t len, size_t name_len)
{
	const char *cur = raw + name_len;
	const char *end = raw + len;
	int count = 0;

	if (name_len >= len || raw[name_len] != ',')
		return 0;

	cur = raw + name_len + 1;
	while (cur <= end && count < SEC_CMD_PARAM_NUM) {
		const char *comma = memchr(cur, ',', end - cur);
		size_t tok_len = comma ? (size_t)(comma - cur) : (size_t)(end - cur);
		char tok[32];

		if (!tok_len || tok_len >= sizeof(tok))
			return -EINVAL;
		memcpy(tok, cur, tok_len);
		tok[tok_len] = '\0';
		if (kstrtoint(tok, 10, &sec_state.cmd_param[count]) < 0)
			return -EINVAL;
		count++;
		if (!comma)
			break;
		cur = comma + 1;
	}

	return 0;
}

static bool sec_name_eq(const char *raw, size_t len, size_t name_len,
			const char *name)
{
	return strlen(name) == name_len && !memcmp(raw, name, name_len);
}

static void sec_complete_handler(const char *result, int status)
{
	sec_append_result(result);
	sec_state.cmd_state = status;
	if (status != SEC_CMD_STATUS_NOT_APPLICABLE)
		sec_state.cmd_state = SEC_CMD_STATUS_WAITING;
}

static ssize_t sec_cmd_store(struct device *dev,
			     struct device_attribute *attr,
			     const char *buf, size_t count)
{
	char raw[SEC_CMD_STR_LEN];
	const char *name;
	size_t len, name_len;
	bool known = false;
	bool unsupported = false;
	int ret;

	if (!buf || count == 0 || count >= SEC_CMD_STR_LEN)
		return -EINVAL;

	len = count;
	if (buf[len - 1] == '\n')
		len--;
	if (!len || len >= SEC_CMD_STR_LEN)
		return -EINVAL;

	name = memchr(buf, ',', len);
	name_len = name ? (size_t)(name - buf) : len;

	mutex_lock(&sec_state_lock);

	memset(sec_state.cmd, 0, sizeof(sec_state.cmd));
	memcpy(sec_state.cmd, buf, len);
	memset(sec_state.cmd_param, 0, sizeof(sec_state.cmd_param));
	sec_state.cmd_state = SEC_CMD_STATUS_RUNNING;
	sec_state.cmd_running = true;

	if (sec_name_eq(buf, len, name_len, "glove_mode") ||
	    sec_name_eq(buf, len, name_len, "low_sensitivity_mode_enable") ||
	    sec_name_eq(buf, len, name_len, "pocket_mode_enable") ||
	    sec_name_eq(buf, len, name_len, "set_low_power_sensitivity"))
		known = true;
	else if (sec_name_eq(buf, len, name_len, "set_particle_detection"))
		unsupported = true;

	if (known) {
		memcpy(raw, buf, len);
		raw[len] = '\0';
		ret = sec_parse_params(raw, len, name_len);
		if (ret < 0) {
			sec_set_not_supported();
			goto out;
		}
	} else if (!unsupported) {
		sec_set_not_supported();
		goto out;
	}

	sec_set_default_result();

	if (unsupported) {
		sec_complete_handler("NG", SEC_CMD_STATUS_FAIL);
		goto out;
	}

	if (sec_name_eq(buf, len, name_len, "glove_mode")) {
		if (sec_state.cmd_param[0] < 0 ||
		    sec_state.cmd_param[0] > 1) {
			sec_complete_handler("NG", SEC_CMD_STATUS_FAIL);
		} else {
			sec_state.glove_mode = sec_state.cmd_param[0];
			sec_notify_clients_locked(SEC_COMPAT_CHANGE_GLOVE);
			sec_complete_handler("OK", SEC_CMD_STATUS_OK);
		}
	} else if (sec_name_eq(buf, len, name_len,
			       "low_sensitivity_mode_enable")) {
		if (sec_state.cmd_param[0] < 0 ||
		    sec_state.cmd_param[0] > 3) {
			sec_complete_handler("NG", SEC_CMD_STATUS_FAIL);
		} else {
			sec_state.low_sensitivity_mode =
				sec_state.cmd_param[0];
			sec_notify_clients_locked(SEC_COMPAT_CHANGE_LOW_SENS);
			sec_complete_handler("OK", SEC_CMD_STATUS_OK);
		}
	} else if (sec_name_eq(buf, len, name_len, "pocket_mode_enable")) {
		if (sec_state.cmd_param[0] < 0 ||
		    sec_state.cmd_param[0] > 1) {
			sec_complete_handler("NG", SEC_CMD_STATUS_FAIL);
		} else {
			sec_state.pocket_mode = sec_state.cmd_param[0];
			sec_notify_clients_locked(SEC_COMPAT_CHANGE_PROXIMITY);
			sec_complete_handler("OK", SEC_CMD_STATUS_OK);
		}
	} else if (sec_name_eq(buf, len, name_len,
			       "set_low_power_sensitivity")) {
		if (sec_state.cmd_param[0] < 0 ||
		    sec_state.cmd_param[0] > 1) {
			sec_complete_handler("NG", SEC_CMD_STATUS_FAIL);
		} else {
			sec_state.low_power_sensitivity =
				sec_state.cmd_param[0];
			sec_notify_clients_locked(SEC_COMPAT_CHANGE_PROXIMITY);
			sec_complete_handler("OK", SEC_CMD_STATUS_OK);
		}
	}

out:
	sec_state.cmd_running = false;
	mutex_unlock(&sec_state_lock);
	return count;
}

static const char *sec_status_string(u8 status)
{
	switch (status) {
	case SEC_CMD_STATUS_RUNNING:
		return "RUNNING";
	case SEC_CMD_STATUS_OK:
		return "OK";
	case SEC_CMD_STATUS_FAIL:
		return "FAIL";
	case SEC_CMD_STATUS_EXPAND:
		return "EXPAND";
	case SEC_CMD_STATUS_NOT_APPLICABLE:
		return "NOT_APPLICABLE";
	default:
		return "WAITING";
	}
}

static ssize_t sec_cmd_status_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	ssize_t ret;

	mutex_lock(&sec_state_lock);
	ret = scnprintf(buf, PAGE_SIZE, "%s\n",
			sec_status_string(sec_state.cmd_state));
	mutex_unlock(&sec_state_lock);

	return ret;
}

static ssize_t sec_cmd_result_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	ssize_t ret;

	mutex_lock(&sec_state_lock);
	ret = scnprintf(buf, PAGE_SIZE, "%s\n", sec_state.cmd_result);
	sec_state.cmd_state = SEC_CMD_STATUS_WAITING;
	mutex_unlock(&sec_state_lock);

	return ret;
}

static ssize_t sec_cmd_list_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s", sec_cmd_list);
}

static ssize_t sec_support_feature_show(struct device *dev,
					struct device_attribute *attr,
					char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", 0);
}

static DEVICE_ATTR(cmd, 0220, NULL, sec_cmd_store);
static DEVICE_ATTR(cmd_status, 0444, sec_cmd_status_show, NULL);
static DEVICE_ATTR(cmd_result, 0444, sec_cmd_result_show, NULL);
static DEVICE_ATTR(cmd_list, 0444, sec_cmd_list_show, NULL);
static DEVICE_ATTR(support_feature, 0444, sec_support_feature_show, NULL);

static struct attribute *sec_tsp_attrs[] = {
	&dev_attr_cmd.attr,
	&dev_attr_cmd_status.attr,
	&dev_attr_cmd_result.attr,
	&dev_attr_cmd_list.attr,
	&dev_attr_support_feature.attr,
	NULL,
};

static const struct attribute_group sec_tsp_group = {
	.attrs = sec_tsp_attrs,
};

static const struct attribute_group *sec_tsp_groups[] = {
	&sec_tsp_group,
	NULL,
};

static int sec_parse_byte(const char *buf, size_t count, int *val)
{
	char tmp[32];
	size_t len;
	char *str;

	if (!buf || !val || !count || count >= sizeof(tmp))
		return -EINVAL;

	len = count;
	memcpy(tmp, buf, len);
	tmp[len] = '\0';
	str = strim(tmp);
	if (!*str)
		return -EINVAL;

	return kstrtoint(str, 10, val);
}

static ssize_t sec_pocket_prox_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	int near = 0;
	bool valid = false;
	int us_near = 0;

#if IS_ENABLED(CONFIG_US_PROXIMITY)
	if (us_prox_get_latest_proximity(&us_near) == 0)
		valid = true;
#endif

	mutex_lock(&sec_state_lock);
	if (sec_state.pocket_written) {
		near = sec_state.pocket_prox;
	} else if (sec_state.proximity_valid) {
		near = sec_state.proximity_near;
	} else if (valid) {
		near = !!us_near;
	}
	mutex_unlock(&sec_state_lock);

	return scnprintf(buf, PAGE_SIZE, "%c\n", near ? '1' : '0');
}

static ssize_t sec_pocket_prox_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t count)
{
	int val;
	int ret;

	ret = sec_parse_byte(buf, count, &val);
	if (ret < 0 || (val != 0 && val != 1))
		return -EINVAL;

	mutex_lock(&sec_state_lock);
	sec_state.pocket_prox = val;
	sec_state.pocket_written = true;
	mutex_unlock(&sec_state_lock);

	return count;
}

static ssize_t sec_check_far_state_show(struct device *dev,
					struct device_attribute *attr,
					char *buf)
{
	int val;

	mutex_lock(&sec_state_lock);
	val = sec_state.check_far_state;
	mutex_unlock(&sec_state_lock);

	return scnprintf(buf, PAGE_SIZE, "%c\n", val ? '1' : '0');
}

static ssize_t sec_check_far_state_store(struct device *dev,
					 struct device_attribute *attr,
					 const char *buf, size_t count)
{
	int val;
	int ret;

	ret = sec_parse_byte(buf, count, &val);
	if (ret < 0 || (val != 0 && val != 1))
		return -EINVAL;

	mutex_lock(&sec_state_lock);
	sec_state.check_far_state = val;
	mutex_unlock(&sec_state_lock);

	return count;
}

static DEVICE_ATTR(pocket_prox, 0664, sec_pocket_prox_show,
		   sec_pocket_prox_store);
static DEVICE_ATTR(check_far_state, 0664, sec_check_far_state_show,
		   sec_check_far_state_store);

static struct attribute *sec_prox_attrs[] = {
	&dev_attr_pocket_prox.attr,
	&dev_attr_check_far_state.attr,
	NULL,
};

static const struct attribute_group sec_prox_group = {
	.attrs = sec_prox_attrs,
};

static const struct attribute_group *sec_prox_groups[] = {
	&sec_prox_group,
	NULL,
};

static void sec_compat_destroy(void)
{
	if (sensors_prox_dev) {
		device_unregister(sensors_prox_dev);
		sensors_prox_dev = NULL;
	}
	if (sec_tsp_dev) {
		device_unregister(sec_tsp_dev);
		sec_tsp_dev = NULL;
	}
	if (sensors_class) {
		class_destroy(sensors_class);
		sensors_class = NULL;
	}
	if (sec_class) {
		class_destroy(sec_class);
		sec_class = NULL;
	}
}

static int sec_compat_create(void)
{
	int ret;

	sec_class = class_create(THIS_MODULE, "sec");
	if (IS_ERR(sec_class)) {
		ret = PTR_ERR(sec_class);
		sec_class = NULL;
		return ret;
	}

	sec_tsp_dev = device_create_with_groups(sec_class, NULL, 0, NULL,
						sec_tsp_groups, "tsp");
	if (IS_ERR(sec_tsp_dev)) {
		ret = PTR_ERR(sec_tsp_dev);
		sec_tsp_dev = NULL;
		goto err;
	}

	sensors_class = class_create(THIS_MODULE, "sensors");
	if (IS_ERR(sensors_class)) {
		ret = PTR_ERR(sensors_class);
		sensors_class = NULL;
		goto err;
	}

	sensors_prox_dev = device_create_with_groups(sensors_class, NULL, 0,
						     NULL, sec_prox_groups,
						     "proximity_sensor");
	if (IS_ERR(sensors_prox_dev)) {
		ret = PTR_ERR(sensors_prox_dev);
		sensors_prox_dev = NULL;
		goto err;
	}

	return 0;

err:
	sec_compat_destroy();
	return ret;
}

int sec_compat_register(struct sec_compat_client *client,
			const struct sec_compat_ops *ops, void *data)
{
	unsigned int changes = 0;
	int ret;

	if (!client || !ops)
		return -EINVAL;

	mutex_lock(&sec_compat_lock);

	if (client->registered) {
		mutex_unlock(&sec_compat_lock);
		return 0;
	}

	if (!sec_compat_users) {
		mutex_lock(&sec_state_lock);
		memset(&sec_state, 0, sizeof(sec_state));
		mutex_unlock(&sec_state_lock);

		ret = sec_compat_create();
		if (ret) {
			mutex_unlock(&sec_compat_lock);
			return ret;
		}
	}

	mutex_lock(&sec_state_lock);
	client->ops = ops;
	client->data = data;
	client->registered = true;
	list_add_tail(&client->node, &sec_clients);
	sec_compat_users++;

	if (sec_state.glove_mode)
		changes |= SEC_COMPAT_CHANGE_GLOVE;
	if (sec_state.low_sensitivity_mode)
		changes |= SEC_COMPAT_CHANGE_LOW_SENS;
	if (sec_state.pocket_mode || sec_state.low_power_sensitivity)
		changes |= SEC_COMPAT_CHANGE_PROXIMITY;
	sec_notify_clients_locked(changes);
	mutex_unlock(&sec_state_lock);

	mutex_unlock(&sec_compat_lock);
	return 0;
}

void sec_compat_unregister(struct sec_compat_client *client)
{
	if (!client)
		return;

	mutex_lock(&sec_compat_lock);
	if (!client->registered) {
		mutex_unlock(&sec_compat_lock);
		return;
	}

	mutex_lock(&sec_state_lock);
	list_del_init(&client->node);
	client->registered = false;
	client->ops = NULL;
	client->data = NULL;
	if (sec_compat_users)
		sec_compat_users--;
	mutex_unlock(&sec_state_lock);

	if (!sec_compat_users)
		sec_compat_destroy();

	mutex_unlock(&sec_compat_lock);
}

bool sec_compat_proximity_poll(void)
{
	bool poll;

	mutex_lock(&sec_state_lock);
	poll = !!sec_state.pocket_mode ||
	       !!sec_state.low_power_sensitivity;
	mutex_unlock(&sec_state_lock);

	return poll;
}

void sec_compat_update_proximity(bool near)
{
	mutex_lock(&sec_state_lock);
	sec_state.proximity_valid = true;
	sec_state.proximity_near = near;
	mutex_unlock(&sec_state_lock);
}

void sec_compat_get_modes(bool *glove_mode, int *low_sensitivity_mode)
{
	bool glove;
	int low;

	mutex_lock(&sec_state_lock);
	glove = !!sec_state.glove_mode;
	low = sec_state.low_sensitivity_mode;
	mutex_unlock(&sec_state_lock);

	if (glove_mode)
		*glove_mode = glove;
	if (low_sensitivity_mode)
		*low_sensitivity_mode = low;
}
