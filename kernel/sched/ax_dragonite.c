// SPDX-License-Identifier: GPL-2.0
/*
 * AxDragonite kernel interfaces: kswapd pinning, per-task boost and
 * named-thread affinity rules.
 */

#include <linux/ctype.h>
#include <linux/cpumask.h>
#include <linux/cpuset.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/pid.h>
#include <linux/proc_fs.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/swap.h>
#include <linux/sysctl.h>
#include <linux/uaccess.h>

#define AX_BOOST_DEFAULT_LEVEL	2
#define AX_BOOST_DEFAULT_MS	1000

static int ax_last_boost_pid;

static int ax_parse_mask(char *str, struct cpumask *mask)
{
	char *s = strstrip(str);
	unsigned long long val;
	int i, ret;

	if (!*s)
		return -EINVAL;

	bitmap_zero(cpumask_bits(mask), nr_cpumask_bits);

	if (strchr(s, '-') || strchr(s, ','))
		return cpulist_parse(s, mask);

	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		ret = kstrtoull(s + 2, 16, &val);
		if (ret)
			return ret;
	} else {
		bool decimal = true;

		for (i = 0; s[i]; i++) {
			if (!isdigit(s[i])) {
				decimal = false;
				break;
			}
		}
		if (!decimal)
			return cpumask_parse(s, mask);

		ret = kstrtoull(s, 10, &val);
		if (ret)
			return ret;
	}

	if (nr_cpu_ids < BITS_PER_LONG && (val >> nr_cpu_ids))
		return -EINVAL;
	for (i = 0; i < nr_cpu_ids; i++) {
		if (val & (1ULL << i))
			set_bit(i, cpumask_bits(mask));
	}

	return 0;
}

static int ax_next_token(char **pp, char **tok)
{
	char *p = *pp;
	char *start;

	while (*p && isspace(*p))
		p++;
	if (!*p) {
		*pp = p;
		return 0;
	}

	start = p;
	while (*p && !isspace(*p))
		p++;
	if (*p)
		*p++ = '\0';

	*pp = p;
	*tok = start;
	return 1;
}

static void ax_clear_all_boosts(void)
{
	struct task_struct *g, *p;

	rcu_read_lock();
	do_each_thread(g, p) {
		if (!(p->flags & PF_KTHREAD))
			set_task_boost_task(p, 0, 0);
	} while_each_thread(g, p);
	rcu_read_unlock();

	ax_last_boost_pid = 0;
}

static int ax_set_boost_str(char *buf, size_t len)
{
	char kbuf[128];
	char *p, *tok;
	int pid, boost = AX_BOOST_DEFAULT_LEVEL;
	unsigned int period = AX_BOOST_DEFAULT_MS;
	struct task_struct *task;
	struct pid *pidp;
	int ntok = 0, ret;

	if (len >= sizeof(kbuf))
		return -EINVAL;
	memcpy(kbuf, buf, len);
	kbuf[len] = '\0';

	p = kbuf;
	if (!ax_next_token(&p, &tok))
		return -EINVAL;

	ret = kstrtoint(tok, 10, &pid);
	if (ret)
		return ret;
	ntok++;

	while (ax_next_token(&p, &tok)) {
		ntok++;
		if (ntok == 2) {
			ret = kstrtoint(tok, 10, &boost);
			if (ret)
				return ret;
		} else if (ntok == 3) {
			ret = kstrtouint(tok, 10, &period);
			if (ret)
				return ret;
		} else {
			return -EINVAL;
		}
	}

	if (pid == 0 && ntok == 1) {
		ax_clear_all_boosts();
		return 0;
	}
	if (pid <= 0 || boost < 0 || boost > 2)
		return -EINVAL;

	pidp = find_get_pid(pid);
	if (!pidp)
		return -ESRCH;
	task = get_pid_task(pidp, PIDTYPE_PID);
	put_pid(pidp);
	if (!task)
		return -ESRCH;

	ret = set_task_boost_task(task, boost, period);
	put_task_struct(task);
	if (!ret)
		ax_last_boost_pid = pid;

	return ret;
}

static ssize_t ax_kswapd_pin_read(struct file *file, char __user *buf,
				  size_t count, loff_t *ppos)
{
	struct cpumask mask;
	char buffer[64];
	int len;

	ax_kswapd_pin_get(&mask);
	len = scnprintf(buffer, sizeof(buffer), "%*pbl\n",
			cpumask_pr_args(&mask));

	return simple_read_from_buffer(buf, count, ppos, buffer, len);
}

static ssize_t ax_kswapd_pin_write(struct file *file, const char __user *buf,
				   size_t count, loff_t *ppos)
{
	struct cpumask mask;
	char kbuf[128];
	size_t len;
	int ret;

	if (count == 0)
		return -EINVAL;
	if (count >= sizeof(kbuf))
		return -EINVAL;

	len = count;
	if (copy_from_user(kbuf, buf, len))
		return -EFAULT;
	kbuf[len] = '\0';

	ret = ax_parse_mask(kbuf, &mask);
	if (ret)
		return ret;

	ret = ax_kswapd_pin_set(&mask);
	if (ret)
		return ret;

	return count;
}

static const struct file_operations ax_kswapd_pin_fops = {
	.read		= ax_kswapd_pin_read,
	.write		= ax_kswapd_pin_write,
	.llseek		= generic_file_llseek,
};

static ssize_t ax_boost_read(struct file *file, char __user *buf,
			     size_t count, loff_t *ppos)
{
	char buffer[32];
	int len;

	len = scnprintf(buffer, sizeof(buffer), "%d\n",
			READ_ONCE(ax_last_boost_pid));

	return simple_read_from_buffer(buf, count, ppos, buffer, len);
}

static ssize_t ax_boost_write(struct file *file, const char __user *buf,
			      size_t count, loff_t *ppos)
{
	char kbuf[128];
	int ret;

	if (count == 0)
		return -EINVAL;
	if (count >= sizeof(kbuf))
		return -EINVAL;

	if (copy_from_user(kbuf, buf, count))
		return -EFAULT;

	ret = ax_set_boost_str(kbuf, count);
	if (ret)
		return ret;

	return count;
}

static const struct file_operations ax_boost_fops = {
	.read		= ax_boost_read,
	.write		= ax_boost_write,
	.llseek		= generic_file_llseek,
};

struct ax_named_rule {
	const char *name;
	struct cpumask mask;
	bool enabled;
};

static DEFINE_SPINLOCK(ax_named_lock);
static struct ax_named_rule ax_named_rules[] = {
	{ .name = "RenderThread" },
	{ .name = "CrRendererMain" },
	{ .name = "UnityMain" },
	{ .name = "GLThread" },
	{ .name = "MainThread" },
	{ .name = "AudioTrack" },
};

static bool ax_named_task_match(struct task_struct *p, const char *name)
{
	if (p->flags & (PF_KTHREAD | PF_NO_SETAFFINITY))
		return false;
	return !strcmp(p->comm, name);
}

static struct task_struct **ax_named_snapshot(const char *name, int *count)
{
	struct task_struct *g, *p;
	struct task_struct **tasks;
	int i = 0, n = 0;

	*count = 0;

	rcu_read_lock();
	do_each_thread(g, p) {
		if (ax_named_task_match(p, name))
			n++;
	} while_each_thread(g, p);
	rcu_read_unlock();

	if (!n)
		return NULL;

	tasks = kcalloc(n, sizeof(*tasks), GFP_KERNEL);
	if (!tasks)
		return NULL;

	rcu_read_lock();
	do_each_thread(g, p) {
		if (i < n && ax_named_task_match(p, name)) {
			get_task_struct(p);
			tasks[i++] = p;
		}
	} while_each_thread(g, p);
	rcu_read_unlock();

	*count = i;
	return tasks;
}

static void ax_named_apply_existing(const char *name,
				    const struct cpumask *mask)
{
	struct task_struct **tasks;
	int count, j;

	tasks = ax_named_snapshot(name, &count);
	for (j = 0; j < count; j++) {
		set_cpus_allowed_ptr(tasks[j], mask);
		put_task_struct(tasks[j]);
	}
	kfree(tasks);
}

static void ax_named_release_existing(const char *name)
{
	struct task_struct **tasks;
	struct cpumask mask;
	int count, j;

	tasks = ax_named_snapshot(name, &count);
	for (j = 0; j < count; j++) {
		cpuset_cpus_allowed(tasks[j], &mask);
		set_cpus_allowed_ptr(tasks[j], &mask);
		put_task_struct(tasks[j]);
	}
	kfree(tasks);
}

static ssize_t ax_named_read(struct file *file, char __user *buf,
			     size_t count, loff_t *ppos)
{
	struct ax_named_rule *rule = PDE_DATA(file_inode(file));
	struct cpumask mask;
	bool enabled;
	char buffer[64];
	int len;

	spin_lock(&ax_named_lock);
	cpumask_copy(&mask, &rule->mask);
	enabled = rule->enabled;
	spin_unlock(&ax_named_lock);

	if (enabled)
		len = scnprintf(buffer, sizeof(buffer), "%*pbl\n",
				cpumask_pr_args(&mask));
	else
		len = scnprintf(buffer, sizeof(buffer), "disabled\n");

	return simple_read_from_buffer(buf, count, ppos, buffer, len);
}

static ssize_t ax_named_write(struct file *file, const char __user *buf,
			      size_t count, loff_t *ppos)
{
	struct ax_named_rule *rule = PDE_DATA(file_inode(file));
	struct cpumask mask;
	char kbuf[128];
	int ret;

	if (count == 0)
		return -EINVAL;
	if (count >= sizeof(kbuf))
		return -EINVAL;

	if (copy_from_user(kbuf, buf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	if (!strcmp(strstrip(kbuf), "disabled")) {
		spin_lock(&ax_named_lock);
		rule->enabled = false;
		spin_unlock(&ax_named_lock);
		ax_named_release_existing(rule->name);
		return count;
	}

	ret = ax_parse_mask(kbuf, &mask);
	if (ret)
		return ret;
	if (cpumask_empty(&mask) ||
	    !cpumask_subset(&mask, cpu_possible_mask) ||
	    !cpumask_intersects(&mask, cpu_online_mask))
		return -EINVAL;

	spin_lock(&ax_named_lock);
	cpumask_copy(&rule->mask, &mask);
	rule->enabled = true;
	spin_unlock(&ax_named_lock);

	ax_named_apply_existing(rule->name, &mask);

	return count;
}

static const struct file_operations ax_named_fops = {
	.read		= ax_named_read,
	.write		= ax_named_write,
	.llseek		= generic_file_llseek,
};

void ax_named_thread_affinity_apply(struct task_struct *tsk)
{
	char comm[TASK_COMM_LEN];
	struct cpumask mask;
	bool matched = false;
	int i;

	if (tsk->flags & (PF_KTHREAD | PF_NO_SETAFFINITY))
		return;

	task_lock(tsk);
	strlcpy(comm, tsk->comm, sizeof(comm));
	task_unlock(tsk);

	for (i = 0; i < ARRAY_SIZE(ax_named_rules); i++) {
		struct ax_named_rule *rule = &ax_named_rules[i];

		if (strcmp(comm, rule->name))
			continue;
		spin_lock(&ax_named_lock);
		if (rule->enabled) {
			cpumask_copy(&mask, &rule->mask);
			matched = true;
		}
		spin_unlock(&ax_named_lock);
		break;
	}

	if (matched && cpumask_intersects(&mask, cpu_online_mask))
		set_cpus_allowed_ptr(tsk, &mask);
}

#ifdef CONFIG_SYSCTL
static int ax_walt_boost_handler(struct ctl_table *table, int write,
				 void *buffer, size_t *lenp, loff_t *ppos)
{
	char *kbuf = buffer;
	char readbuf[32];
	char tmp[128];
	int ret, len;

	if (!write) {
		if (*ppos) {
			*lenp = 0;
			return 0;
		}
		len = scnprintf(readbuf, sizeof(readbuf), "%d\n",
				READ_ONCE(ax_last_boost_pid));
		if (len > *lenp)
			len = *lenp;
		memcpy(kbuf, readbuf, len);
		*lenp = len;
		*ppos += len;
		return 0;
	}

	if (*lenp >= sizeof(tmp))
		return -EINVAL;
	memcpy(tmp, kbuf, *lenp);
	ret = ax_set_boost_str(tmp, *lenp);
	if (ret)
		return ret;

	*ppos += *lenp;
	return 0;
}

static struct ctl_table ax_walt_sysctls[] = {
	{
		.procname	= "nt_sched_per_task_boost",
		.mode		= 0644,
		.proc_handler	= ax_walt_boost_handler,
	},
	{ }
};
#endif

static int __init ax_dragonite_init(void)
{
#ifdef CONFIG_PROC_FS
	struct proc_dir_entry *dir, *ndir;
	int i;

	dir = proc_mkdir("ax_dragonite", NULL);
	if (dir) {
		proc_create("kswapd_pin", 0644, dir, &ax_kswapd_pin_fops);
		proc_create("boost", 0644, dir, &ax_boost_fops);
	}

	ndir = proc_mkdir("ax_named_thread_affinity", NULL);
	if (ndir) {
		for (i = 0; i < ARRAY_SIZE(ax_named_rules); i++)
			proc_create_data(ax_named_rules[i].name, 0644, ndir,
					 &ax_named_fops, &ax_named_rules[i]);
	}
#endif
#ifdef CONFIG_SYSCTL
	register_sysctl("walt", ax_walt_sysctls);
#endif
	return 0;
}

late_initcall(ax_dragonite_init);
