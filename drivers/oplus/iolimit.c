/* SPDX-License-Identifier: GPL-2.0-only */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/atomic.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/cgroup.h>
#include <linux/blk-cgroup.h>
#include <linux/preempt.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <linux/time.h>
#include <linux/math64.h>
#include <linux/delay.h>
#include "iolimit.h"

#define OPLUS_IOLIMIT_MAX_LIMIT		((u64)U32_MAX)
#define OPLUS_IOLIMIT_MAX_BURST		(256ULL * 1024)
#define OPLUS_IOLIMIT_MAX_DEBT_SEC	10ULL
#define OPLUS_IOLIMIT_MIN_WAIT_NS	(2ULL * NSEC_PER_MSEC)
#define OPLUS_IOLIMIT_MAX_SLEEP_NS	(50ULL * NSEC_PER_MSEC)

#define OPLUS_IOLIMIT_RUS_DISABLED	90ULL
#define OPLUS_IOLIMIT_RUS_ENABLED	91ULL

struct oplus_iolimit_bucket {
	spinlock_t lock;
	u64 limit;
	s64 tokens;
	u64 last_ns;
};

struct oplus_iolimit_cpd {
	struct blkcg_policy_data cpd;
	struct oplus_iolimit_bucket bucket;
};

struct oplus_iolimit_pid {
	struct list_head node;
	pid_t pid;
};

static struct blkcg_policy oplus_iolimit_policy;

static struct proc_dir_entry *iolimit_dir;

static atomic_t active_cgroups = ATOMIC_INIT(0);
static DEFINE_SPINLOCK(pid_list_lock);
static LIST_HEAD(pid_list);
static atomic_t pid_count = ATOMIC_INIT(0);

static struct oplus_iolimit_bucket global_bucket;
static u64 global_raw_limit = OPLUS_IOLIMIT_RUS_ENABLED;

static inline struct oplus_iolimit_cpd *
cpd_to_iolimit(struct blkcg_policy_data *cpd)
{
	return container_of(cpd, struct oplus_iolimit_cpd, cpd);
}

/*
 * Charge @bytes against @bucket and return how long the caller should wait
 * to keep the average rate at or below bucket->limit bytes/second.
 */
static u64 oplus_iolimit_charge(struct oplus_iolimit_bucket *bucket, size_t bytes)
{
	unsigned long flags;
	u64 limit, refill, burst, wait_ns = 0;
	u64 now, delta;
	s64 tokens, min_tokens;

	spin_lock_irqsave(&bucket->lock, flags);
	limit = bucket->limit;
	if (!limit) {
		spin_unlock_irqrestore(&bucket->lock, flags);
		return 0;
	}

	now = ktime_get_ns();
	if (!bucket->last_ns) {
		bucket->last_ns = now;
		delta = 0;
	} else if (now > bucket->last_ns) {
		delta = now - bucket->last_ns;
	} else {
		delta = 0;
	}
	bucket->last_ns = now;

	/* Cap the refill window to one second so the multiply cannot overflow. */
	if (delta > NSEC_PER_SEC)
		delta = NSEC_PER_SEC;
	refill = div64_u64(delta * limit, NSEC_PER_SEC);

	tokens = bucket->tokens + (s64)refill;
	burst = min_t(u64, limit, OPLUS_IOLIMIT_MAX_BURST);
	if (tokens > (s64)burst)
		tokens = (s64)burst;

	tokens -= (s64)bytes;

	/* Limit accumulated debt so waits stay bounded. */
	min_tokens = -(s64)(limit * OPLUS_IOLIMIT_MAX_DEBT_SEC);
	if (tokens < min_tokens)
		tokens = min_tokens;
	bucket->tokens = tokens;

	if (tokens < 0) {
		u64 debt = (u64)(-tokens);
		u64 rem;
		u64 sec = div64_u64_rem(debt, limit, &rem);

		wait_ns = sec * NSEC_PER_SEC;
		wait_ns += div64_u64(rem * NSEC_PER_SEC, limit);
	}
	spin_unlock_irqrestore(&bucket->lock, flags);
	return wait_ns;
}

static void oplus_iolimit_delay(u64 wait_ns)
{
	while (wait_ns) {
		u64 chunk_ns = min_t(u64, wait_ns, OPLUS_IOLIMIT_MAX_SLEEP_NS);
		unsigned long min_us, max_us;

		if (fatal_signal_pending(current))
			break;

		min_us = div64_u64(chunk_ns + NSEC_PER_USEC - 1,
				   NSEC_PER_USEC);
		if (!min_us)
			min_us = 1;
		max_us = min_us + max_t(unsigned long, 1UL, min_us / 10);
		usleep_range(min_us, max_us);
		wait_ns -= chunk_ns;
	}
}

void oplus_iolimit_account_write(size_t bytes)
{
	u64 wait_cg = 0;
	u64 wait_global = 0;
	u64 wait_ns;

	if (!bytes)
		return;

	if (unlikely(in_interrupt() || irqs_disabled() ||
		     (current->flags & PF_KTHREAD)))
		return;
#ifdef CONFIG_PREEMPT_COUNT
	if (unlikely(!preemptible()))
		return;
#endif

	if (!atomic_read(&active_cgroups) && !atomic_read(&pid_count))
		return;

	if (atomic_read(&active_cgroups)) {
		struct cgroup_subsys_state *css = task_get_blkcg_css(current);

		if (css) {
			struct blkcg *blkcg = css_to_blkcg(css);
			struct blkcg_policy_data *cpd =
				blkcg_to_cpd(blkcg, &oplus_iolimit_policy);

			if (cpd) {
				struct oplus_iolimit_cpd *iolimit =
					cpd_to_iolimit(cpd);

				if (READ_ONCE(iolimit->bucket.limit))
					wait_cg = oplus_iolimit_charge(
						&iolimit->bucket, bytes);
			}
			css_put(css);
		}
	}

	if (atomic_read(&pid_count) && READ_ONCE(global_bucket.limit)) {
		struct oplus_iolimit_pid *entry;
		unsigned long flags;
		bool limited = false;

		spin_lock_irqsave(&pid_list_lock, flags);
		list_for_each_entry(entry, &pid_list, node) {
			if (entry->pid == current->tgid ||
			    entry->pid == current->pid) {
				limited = true;
				break;
			}
		}
		spin_unlock_irqrestore(&pid_list_lock, flags);

		if (limited)
			wait_global = oplus_iolimit_charge(&global_bucket,
							   bytes);
	}

	wait_ns = max(wait_cg, wait_global);
	if (wait_ns >= OPLUS_IOLIMIT_MIN_WAIT_NS)
		oplus_iolimit_delay(wait_ns);
}
EXPORT_SYMBOL_GPL(oplus_iolimit_account_write);

static struct blkcg_policy_data *iolimit_cpd_alloc(gfp_t gfp)
{
	struct oplus_iolimit_cpd *iolimit;

	iolimit = kzalloc(sizeof(*iolimit), gfp);
	if (!iolimit)
		return NULL;
	return &iolimit->cpd;
}

static void iolimit_cpd_init(struct blkcg_policy_data *cpd)
{
	struct oplus_iolimit_cpd *iolimit = cpd_to_iolimit(cpd);

	spin_lock_init(&iolimit->bucket.lock);
	iolimit->bucket.limit = 0;
	iolimit->bucket.tokens = 0;
	iolimit->bucket.last_ns = 0;
}

static void iolimit_cpd_free(struct blkcg_policy_data *cpd)
{
	struct oplus_iolimit_cpd *iolimit = cpd_to_iolimit(cpd);

	if (iolimit->bucket.limit)
		atomic_dec(&active_cgroups);
	kfree(iolimit);
}

static u64 iolimit_cft_read_u64(struct cgroup_subsys_state *css,
				struct cftype *cft)
{
	struct blkcg *blkcg = css_to_blkcg(css);
	struct blkcg_policy_data *cpd = blkcg_to_cpd(blkcg,
						     &oplus_iolimit_policy);
	struct oplus_iolimit_cpd *iolimit;
	unsigned long flags;
	u64 limit;

	if (!cpd)
		return 0;

	iolimit = cpd_to_iolimit(cpd);
	spin_lock_irqsave(&iolimit->bucket.lock, flags);
	limit = iolimit->bucket.limit;
	spin_unlock_irqrestore(&iolimit->bucket.lock, flags);
	return limit;
}

static int iolimit_cft_write_u64(struct cgroup_subsys_state *css,
				 struct cftype *cft, u64 val)
{
	struct blkcg *blkcg = css_to_blkcg(css);
	struct blkcg_policy_data *cpd = blkcg_to_cpd(blkcg,
						     &oplus_iolimit_policy);
	struct oplus_iolimit_cpd *iolimit;
	unsigned long flags;
	u64 old;

	if (!cpd)
		return -ENODEV;
	if (val > OPLUS_IOLIMIT_MAX_LIMIT)
		return -EINVAL;

	iolimit = cpd_to_iolimit(cpd);
	spin_lock_irqsave(&iolimit->bucket.lock, flags);
	old = iolimit->bucket.limit;
	iolimit->bucket.limit = val;
	iolimit->bucket.tokens = val ?
		min_t(u64, val, OPLUS_IOLIMIT_MAX_BURST) : 0;
	iolimit->bucket.last_ns = val ? ktime_get_ns() : 0;
	if (!old && val)
		atomic_inc(&active_cgroups);
	else if (old && !val)
		atomic_dec(&active_cgroups);
	spin_unlock_irqrestore(&iolimit->bucket.lock, flags);

	return 0;
}

static struct cftype oplus_iolimit_files[] = {
	{
		.name = "iolimit.write_max",
		.read_u64 = iolimit_cft_read_u64,
		.write_u64 = iolimit_cft_write_u64,
	},
	{ }	/* terminate */
};

static struct blkcg_policy oplus_iolimit_policy = {
	.legacy_cftypes = oplus_iolimit_files,
	.cpd_alloc_fn = iolimit_cpd_alloc,
	.cpd_init_fn = iolimit_cpd_init,
	.cpd_free_fn = iolimit_cpd_free,
};

static void oplus_iolimit_set_global_limit(u64 val)
{
	unsigned long flags;

	spin_lock_irqsave(&global_bucket.lock, flags);
	global_raw_limit = val;
	if (val == 0 || val == OPLUS_IOLIMIT_RUS_DISABLED ||
	    val == OPLUS_IOLIMIT_RUS_ENABLED) {
		global_bucket.limit = 0;
		global_bucket.tokens = 0;
		global_bucket.last_ns = 0;
	} else {
		global_bucket.limit = val;
		global_bucket.tokens =
			min_t(u64, val, OPLUS_IOLIMIT_MAX_BURST);
		global_bucket.last_ns = ktime_get_ns();
	}
	spin_unlock_irqrestore(&global_bucket.lock, flags);
}

static ssize_t proc_write_limit_read(struct file *file, char __user *ubuf,
				     size_t count, loff_t *ppos)
{
	char kbuf[32];
	unsigned long flags;
	u64 val;
	int len;

	spin_lock_irqsave(&global_bucket.lock, flags);
	val = global_raw_limit;
	spin_unlock_irqrestore(&global_bucket.lock, flags);

	len = scnprintf(kbuf, sizeof(kbuf), "%llu\n", val);
	return simple_read_from_buffer(ubuf, count, ppos, kbuf, len);
}

static ssize_t proc_write_limit_write(struct file *file,
				      const char __user *ubuf, size_t count,
				      loff_t *ppos)
{
	char kbuf[32];
	char *s;
	unsigned long long val;
	int ret;

	if (count == 0 || count >= sizeof(kbuf))
		return -EINVAL;
	if (copy_from_user(kbuf, ubuf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	s = skip_spaces(kbuf);
	ret = kstrtoull(s, 10, &val);
	if (ret)
		return ret;
	if (val > OPLUS_IOLIMIT_MAX_LIMIT)
		return -EINVAL;

	oplus_iolimit_set_global_limit(val);
	return count;
}

static const struct file_operations proc_write_limit_fops = {
	.read = proc_write_limit_read,
	.write = proc_write_limit_write,
	.llseek = default_llseek,
};

static ssize_t proc_procs_read(struct file *file, char __user *ubuf,
			       size_t count, loff_t *ppos)
{
	struct oplus_iolimit_pid *entry;
	unsigned long flags;
	char *kbuf;
	size_t len = 0;
	ssize_t ret;

	if (*ppos != 0)
		return 0;

	kbuf = kzalloc(4096, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	spin_lock_irqsave(&pid_list_lock, flags);
	list_for_each_entry(entry, &pid_list, node) {
		if (len >= 4096 - 16)
			break;
		len += scnprintf(kbuf + len, 4096 - len, "%d\n",
				 entry->pid);
	}
	spin_unlock_irqrestore(&pid_list_lock, flags);

	ret = simple_read_from_buffer(ubuf, count, ppos, kbuf, len);
	kfree(kbuf);
	return ret;
}

static ssize_t proc_procs_write(struct file *file,
				const char __user *ubuf, size_t count,
				loff_t *ppos)
{
	struct oplus_iolimit_pid *entry, *found = NULL, *new_entry = NULL;
	unsigned long flags;
	char kbuf[32];
	char *s;
	long pid;
	bool del = false;
	int ret;

	if (count == 0 || count >= sizeof(kbuf))
		return -EINVAL;
	if (copy_from_user(kbuf, ubuf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	s = skip_spaces(kbuf);
	if (*s == 'd' || *s == 'D') {
		del = true;
		s++;
	}

	ret = kstrtol(s, 10, &pid);
	if (ret)
		return ret;
	if (pid <= 0 || pid > INT_MAX)
		return -EINVAL;

	if (del) {
		spin_lock_irqsave(&pid_list_lock, flags);
		list_for_each_entry(entry, &pid_list, node) {
			if (entry->pid == (pid_t)pid) {
				found = entry;
				list_del(&entry->node);
				atomic_dec(&pid_count);
				break;
			}
		}
		spin_unlock_irqrestore(&pid_list_lock, flags);
		kfree(found);
	} else {
		bool exists = false;

		new_entry = kmalloc(sizeof(*new_entry), GFP_KERNEL);
		if (!new_entry)
			return -ENOMEM;
		new_entry->pid = (pid_t)pid;

		spin_lock_irqsave(&pid_list_lock, flags);
		list_for_each_entry(entry, &pid_list, node) {
			if (entry->pid == (pid_t)pid) {
				exists = true;
				break;
			}
		}
		if (!exists) {
			list_add_tail(&new_entry->node, &pid_list);
			atomic_inc(&pid_count);
		}
		spin_unlock_irqrestore(&pid_list_lock, flags);
		if (exists)
			kfree(new_entry);
	}

	return count;
}

static const struct file_operations proc_procs_fops = {
	.read = proc_procs_read,
	.write = proc_procs_write,
	.llseek = default_llseek,
};

static int __init oplus_iolimit_init(void)
{
	int ret;

	spin_lock_init(&global_bucket.lock);
	global_bucket.limit = 0;
	global_bucket.tokens = 0;
	global_bucket.last_ns = 0;
	global_raw_limit = OPLUS_IOLIMIT_RUS_ENABLED;

	iolimit_dir = proc_mkdir("iolimit", NULL);
	if (!iolimit_dir) {
		pr_err("iolimit: failed to create /proc/iolimit\n");
		return -ENOMEM;
	}

	if (!proc_create("procs", 0666, iolimit_dir, &proc_procs_fops))
		pr_err("iolimit: failed to create /proc/iolimit/procs\n");
	if (!proc_create("write_bytes_limit", 0666, iolimit_dir,
			 &proc_write_limit_fops))
		pr_err("iolimit: failed to create /proc/iolimit/write_bytes_limit\n");

	ret = blkcg_policy_register(&oplus_iolimit_policy);
	if (ret)
		pr_err("iolimit: failed to register blkcg policy: %d\n", ret);

	pr_info("iolimit: OPLUS I/O limit interfaces initialized\n");
	return 0;
}

static void __exit oplus_iolimit_exit(void)
{
	struct oplus_iolimit_pid *entry, *tmp;
	LIST_HEAD(free_list);
	unsigned long flags;

	blkcg_policy_unregister(&oplus_iolimit_policy);

	if (iolimit_dir) {
		remove_proc_entry("procs", iolimit_dir);
		remove_proc_entry("write_bytes_limit", iolimit_dir);
		remove_proc_entry("iolimit", NULL);
	}

	spin_lock_irqsave(&pid_list_lock, flags);
	list_for_each_entry_safe(entry, tmp, &pid_list, node) {
		list_del(&entry->node);
		list_add(&entry->node, &free_list);
	}
	spin_unlock_irqrestore(&pid_list_lock, flags);
	list_for_each_entry_safe(entry, tmp, &free_list, node) {
		list_del(&entry->node);
		kfree(entry);
	}
}

module_init(oplus_iolimit_init);
module_exit(oplus_iolimit_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("OPLUS ColorOS-compatible I/O bandwidth limit interfaces");
