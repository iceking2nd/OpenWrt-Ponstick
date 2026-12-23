/*
 * LED Kernel ONU Trigger
 *
 * Toggles the LED to reflect the link and traffic state of a named ONU device
 *
 * Copyright 2007 Oliver Jowett <oliver@opencloud.com>
 *
 * Derived from ledtrig-timer.c which is:
 *  Copyright 2005-2006 Openedhand Ltd.
 *  Author: Richard Purdie <rpurdie@openedhand.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */

#if defined(LINUX) && !defined(ONU_SIMULATION)

#include <linux/module.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/device.h>
#include <linux/timer.h>
#include <linux/ctype.h>
#include <linux/leds.h>
#include <linux/version.h>
#include <net/net_namespace.h>
#include <gpon_island.h>	/* the one CPU the GPON drivers run on */ /*@ #FAITHFUL-DEVIATION(gpon cpu0 island): the GPON drivers' CPU on SMP (TASKS #535, W707) */

#include "drv_onu_notifier.h"
#include "drv_onu_led_trigger.h"

/* Linux 6.16 renamed from_timer() to timer_container_of(): define the new name on older kernels, so the call
   site needs no version check. */
/*@ Linux 6.16 renamed from_timer() to timer_container_of(); define the new
   spelling on older kernels so the call site stays version-agnostic. (#581) */
#if !defined(timer_container_of)
#define timer_container_of(var, callback_timer, timer_fieldname) \
	from_timer(var, callback_timer, timer_fieldname)
#endif

/*
 * Configurable sysfs attributes:
 *
 * device_name - network device name to monitor
 *
 * interval - duration of LED blink, in milliseconds
 *
 * mode - either "none" (LED is off) or a space separated list of one or more of:
 *   link: LED's normal state reflects whether the link is up (has carrier) or not
 *   tx:   LED blinks on transmitted data
 *   rx:   LED blinks on receive data
 *
 * Some suggestions:
 *
 *  Simple link status LED for first ethernet port:
 *  $ echo onu >someled/trigger
 *  $ echo mac0 >someled/device_name
 *  $ echo link >someled/mode
 *
 *  Ethernet-style link/activity LED for first ethernet port:
 *  $ echo onu >someled/trigger
 *  $ echo mac0 >someled/device_name
 *  $ echo "link tx rx" >someled/mode
 *
 *  Modem-style tx/rx LEDs for GPON uplink:
 *  $ echo onu >led1/trigger
 *  $ echo gpon >led1/device_name
 *  $ echo tx >led1/mode
 *  $ echo onu >led2/trigger
 *  $ echo gpon >led2/device_name
 *  $ echo rx >led2/mode
 *
 */

/* Set the LED through the kernel's LED core, as the vendor's 7.5.1 trigger does (it passes only 0 and 255).
   The core handles what an open-coded copy would miss: an LED that has only the blocking setter (a sleeping GPIO, a
   PHY LED), and LED_BLINK_SW — while a software blink owns the LED the core leaves led_cdev->brightness alone, and
   the timer below reads that field back to decide whether a call is needed. led_set_brightness() is safe from the
   timer softirq on this kernel: it sleeps nowhere. */
/*@* #FAITHFUL-PORT(999zzzzb6): CALL THE KERNEL LED CORE, as the oracle does.

    This wrapper open-coded a 4.5.0-era copy of `led_set_brightness()`; patch 200 only RENAMED
    it for the 6.x API. The ORACLE does not have it at all — `mod_onu_led_trigger.ko` makes
    FIVE real `R_MIPS_26` calls to `led_set_brightness` (`.rel.text` @+0xbc, +0xd0, +0x5d4,
    +0x650, +0x66c; zero HI16/LO16/_32, so it is never address-taken), passing only 0 and 255.
    ⭐ The oracle IS this source file with the inline deleted: its `.rodata` carries our exact
    string set (" \t\n", none/tx/rx/link, device_name/mode/interval/onu) and its trigger_data
    layout matches ours field-for-field, offset only by 3.10's timer_list being 0x1c vs 6.12's
    0x14. So this is a RESTORATION, not a redesign.

    WHAT THE OPEN-CODED COPY GOT RIGHT, and it is most of it: the `max_brightness` clamp and
    the `LED_SUSPENDED` ordering are both faithful. TWO THINGS IT MISSED, and neither depends
    on the brightness value:
      · 6.12's core returns **-ENOTSUPP when `brightness_set` is NULL** and routes to
        `brightness_set_blocking` through a work item (led-core.c:47-52). NULL is LEGAL — two
        in-tree producers make it so: `leds-gpio.c:90-93` for a sleeping GPIO, and
        `phy_device.c:3435`, which sets ONLY the blocking op for every PHY LED. Our five
        `jalr $2` sites had NO guard between the pointer load and the call.
        ⚠ A raw count says otherwise and is wrong: there are SEVEN `lw $2,0x18(` loads in the
        module and two ARE followed by `beqz` — but those are `led_onu_data.onu_dev`, a
        different struct at the same displacement. Dumping the parents is what settles it.
      · `LED_BLINK_SW`: the core deliberately does NOT write `led_cdev->brightness` while a
        software blink owns it — and that is the very field the oracle READS BACK (@+0x620,
        @+0x640) to decide whether to call at all. Ours wrote it, so the activity state machine
        would sample the blink phase.
    ⚠ CONTAINMENT, NOT JUSTIFICATION: today no `leds` node exists in the DTS, no `config led`
    is shipped, and stock's own /etc/init.d/led has no `onu` arm — so the oracle's five sites
    are dead on the production unit too. One `leds` node removes all of that, and this module
    is AUTOLOADed.
    ⚠ ATOMIC-SAFE, checked rather than assumed: 6.12's `led_set_brightness` body uses only
    `test_bit`/`set_bit`/`schedule_work`. No mutex, no `del_timer_sync`, no `flush_work` —
    older kernels DID call `del_timer_sync` there, which would have been illegal from our timer
    softirq. `EXPORT_SYMBOL_GPL`, and this module is GPL.
    ⚠ DELIBERATELY NOT behaviour-preserving under LED_BLINK_SW; that is the point of the fix. */
static inline void onu_led_set_brightness(struct led_classdev *led_cdev,
                                        enum led_brightness value)
{
	led_set_brightness(led_cdev, value);
}

#define MODE_LINK 1
#define MODE_TX   2
#define MODE_RX   4

/* The lock is real on an SMP kernel. The timer takes it in softirq context on the GPON CPU, so every process-context
   holder (the shows, the stores, deactivate) takes it with bottom halves off; else the timer, run at that CPU's next
   interrupt exit, would spin on a lock its own CPU holds. The vendor's trigger was built for a uniprocessor kernel,
   where this lock is nothing. */
/*@ #FAITHFUL-DEVIATION(gpon smp real locks) — DEVIATIONS §F F-ISLAND sub-row (W1433 part AU7). 7.5.1's trigger imports no
   lock symbol: on its UP kernel this rwlock is nothing and the timer below never interleaves a process context. On our SMP
   kernel it is a real lock taken by the timer softirq on CPU0, so every process-context holder (the shows, the stores —
   which run on CPU0 through gpon_island_call — and deactivate) takes it with BHs off: else the timer, run on CPU0's next
   interrupt exit, spins on a lock its own CPU holds. The timer tests onu_dev under the lock (deactivate may clear it from
   CPU1). On one CPU these are the plain calls. */
struct led_onu_data {
	rwlock_t lock;
	struct timer_list timer;
	struct led_classdev *led_cdev;
	struct onu_notifier_device *onu_dev;
	char device_name[IFNAMSIZ];
	unsigned interval;
	unsigned mode;
	unsigned link_up;
	unsigned last_activity;
};

static void set_baseline_state(struct led_onu_data *trigger_data)
{
	if ((trigger_data->mode & MODE_LINK) != 0 && trigger_data->link_up)
		onu_led_set_brightness(trigger_data->led_cdev, LED_FULL);
	else
		onu_led_set_brightness(trigger_data->led_cdev, LED_OFF);

	mod_timer(&trigger_data->timer, jiffies + trigger_data->interval);
}

static ssize_t led_device_name_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;

	read_lock_bh(&trigger_data->lock);
	sprintf(buf, "%s\n", trigger_data->device_name);
	read_unlock_bh(&trigger_data->lock);

	/* The length of the text, as sysfs expects. The vendor's 7.5.1 trigger returns one more (the terminating NUL), here
	   and in the other two shows. */
	/*@ #FAITHFUL-FIX(led trigger show length) — DEVIATIONS §C (W1436 part DF item 3, found by the outside review):
	   7.5.1 returns strlen + 1 here and in the other two shows (.text+0x1fc / +0x1b4 / +0x4b8 `addiu $2,$2,0x1`), so
	   every read of the attribute carries the terminating NUL after the newline. The text's length, as sysfs expects. */
	return strlen(buf);
}

static ssize_t led_device_name_store(struct device *dev,
				     struct device_attribute *attr, const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;

	if (size < 0 || size >= IFNAMSIZ)
		return -EINVAL;

	write_lock_bh(&trigger_data->lock);

	strcpy(trigger_data->device_name, buf);
	if (size > 0 && trigger_data->device_name[size-1] == '\n')
		trigger_data->device_name[size-1] = 0;

	/* An empty name, or one no device has, lets go of everything: no device, no link, the LED off, and the timer's next
	   pass ends. (The vendor's 7.5.1 trigger keeps the old device on an empty name and the old link state on an unknown
	   one, so the LED goes on showing a device the attribute no longer names.) The look-up is never asked for "". */
	/*@ #FAITHFUL-FIX(led trigger release) — DEVIATIONS §C (W1436 part DF item 3, found by the outside review). 7.5.1
	   (.text+0x4c4) skips everything on an EMPTY name (0x530 `beqz` to the return): the device bound before stays in
	   +0x20 and the timer keeps driving the LED from it, though the name now reads empty; on a name no device has it
	   drops the device (0x548 stores the NULL) but keeps the old link state, and the LED stays as that device left it.
	   Ours lets go in both cases: no device, no link, the LED off, and the timer's next pass ends (with no device it
	   does not re-arm). A name that is found behaves as 7.5.1's.
	   onu_get_by_name is still never asked for "" (it would match a free slot — DEVIATIONS §D B8b). */
	trigger_data->onu_dev = trigger_data->device_name[0] != 0 ?
		onu_get_by_name(trigger_data->device_name) : NULL;
	trigger_data->link_up = trigger_data->onu_dev != NULL &&
		(onu_get_flags(trigger_data->onu_dev) & ONU_LOWER_UP) != 0;
	set_baseline_state(trigger_data); /* updates LEDs, may start timers */

	write_unlock_bh(&trigger_data->lock);
	return size;
}

/* A sysfs write runs on any CPU; the three stores reach mod_onu and arm the poll timer, and mod_timer() homes a timer
   on the CPU that arms it. So each store runs on the GPON CPU through gpon_island_call(): the timer then lives there
   and its callback runs there too (the timer is TIMER_PINNED: on a kernel whose idle CPUs stop their tick, another CPU
   may run the callback of a timer that is not). The buffer is the kernel's copy, not user memory. */
struct led_island_store {
	ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t);
	struct device *dev;
	struct device_attribute *attr;
	const char *buf;
	size_t size;
};

static long led_store_on_island(void *arg)
{
	struct led_island_store *a = arg;

	return a->store(a->dev, a->attr, a->buf, a->size);
}

static ssize_t led_island_store_call(ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t),
				     struct device *dev, struct device_attribute *attr, const char *buf, size_t size)
{
	struct led_island_store a = { store, dev, attr, buf, size };

	return (ssize_t)gpon_island_call(led_store_on_island, &a, "onu led trigger store");
}

static ssize_t led_device_name_store_island(struct device *dev, struct device_attribute *attr, const char *buf, size_t size)
{
	return led_island_store_call(led_device_name_store, dev, attr, buf, size);
}

static DEVICE_ATTR(device_name, 0644, led_device_name_show, led_device_name_store_island);

static ssize_t led_mode_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;

	read_lock_bh(&trigger_data->lock);

	if (trigger_data->mode == 0) {
		strcpy(buf, "none\n");
	} else {
		if (trigger_data->mode & MODE_LINK)
			strcat(buf, "link ");
		if (trigger_data->mode & MODE_TX)
			strcat(buf, "tx ");
		if (trigger_data->mode & MODE_RX)
			strcat(buf, "rx ");
		strcat(buf, "\n");
	}

	read_unlock_bh(&trigger_data->lock);

	return strlen(buf);	/*@ #FAITHFUL-FIX(led trigger show length): 7.5.1 adds 1 (the NUL) */
}

static ssize_t led_mode_store(struct device *dev,
			      struct device_attribute *attr, const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;
	char copybuf[32];
	int new_mode = -1;
	char *p, *token;

	/* take a copy since we don't want to trash the inbound buffer when using strsep */
	strncpy(copybuf, buf, sizeof(copybuf));
	copybuf[31] = 0;
	p = copybuf;

	while ((token = strsep(&p, " \t\n")) != NULL) {
		if (!*token)
			continue;

		if (new_mode == -1)
			new_mode = 0;

		if (!strcmp(token, "none"))
			new_mode = 0;
		else if (!strcmp(token, "tx"))
			new_mode |= MODE_TX;
		else if (!strcmp(token, "rx"))
			new_mode |= MODE_RX;
		else if (!strcmp(token, "link"))
			new_mode |= MODE_LINK;
		else
			return -EINVAL;
	}

	if (new_mode == -1)
		return -EINVAL;

	write_lock_bh(&trigger_data->lock);
	trigger_data->mode = new_mode;
	set_baseline_state(trigger_data);
	write_unlock_bh(&trigger_data->lock);

	return size;
}

static ssize_t led_mode_store_island(struct device *dev, struct device_attribute *attr, const char *buf, size_t size)
{
	return led_island_store_call(led_mode_store, dev, attr, buf, size);
}

static DEVICE_ATTR(mode, 0644, led_mode_show, led_mode_store_island);

static ssize_t led_interval_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;

	read_lock_bh(&trigger_data->lock);
	sprintf(buf, "%u\n", jiffies_to_msecs(trigger_data->interval));
	read_unlock_bh(&trigger_data->lock);

	return strlen(buf);	/*@ #FAITHFUL-FIX(led trigger show length): 7.5.1 adds 1 (the NUL) */
}

static ssize_t led_interval_store(struct device *dev,
				  struct device_attribute *attr, const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct led_onu_data *trigger_data = led_cdev->trigger_data;
	/* Three outcomes, as in the vendor's 7.5.1 trigger: text that is not a number returns kstrtoul()'s own error; a
	   number outside 5..10000 returns 0 (not -EINVAL); a good value returns the size written. */
	/*@ 🔴 #FAITHFUL-PORT(999zzzzj3): simple_strtoul() CANNOT DISTINGUISH "not a number" FROM
	   "a number that parsed cleanly", so 999zzzzb8's `int ret = 0;` default (below, kept)
	   quietly started answering BOTH failure classes the oracle keeps separate. Verified
	   against mod_onu_led_trigger.ko .text+0xfc (a4_specs/W163 §7.6), re-disassembled here:
	   `124 jal _kstrtoul` / `12c bnez $2,0x15c` -- between the branch and the epilogue at
	   0x15c NO instruction writes $2, so a PARSE failure returns _kstrtoul's OWN ERRNO
	   unchanged. Only a numeric-but-out-of-[5,10000] value falls through to the SEPARATE
	   `beqz $3,0x160` arm that 999zzzzb8 fixed to literal 0. kstrtoul() is the 6.12 rename of
	   _kstrtoul (both EXPORT_SYMBOL on our kernel -- neither is a forced KAPI substitution,
	   see port_scoping/review/11_led_trigger.md §5 item 1, which first found this by hand)
	   and gives the same three-way return the oracle has: its own negative errno on a parse
	   failure, 0 on a range failure (999zzzzb8's fix, preserved verbatim below), and `size`
	   (the oracle's own $17 = "count") on success. */
	unsigned long value;
	int ret = kstrtoul(buf, 10, &value);

	if (ret)
		return ret;

	/* out of range: 0, as said above */
	/*@ #FAITHFUL-PORT(999zzzzb8), preserved unchanged: STOCK RETURNS 0 HERE, NOT -EINVAL --
	   full citation in that patch's header (mod_onu_led_trigger.ko .text+0x13c/0x160). */
	if (value < 5 || value > 10000)
		return 0;

	write_lock_bh(&trigger_data->lock);
	trigger_data->interval = msecs_to_jiffies(value);
	set_baseline_state(trigger_data); // resets timer
	write_unlock_bh(&trigger_data->lock);

	return size;
}

static ssize_t led_interval_store_island(struct device *dev, struct device_attribute *attr, const char *buf, size_t size)
{
	return led_island_store_call(led_interval_store, dev, attr, buf, size);
}

static DEVICE_ATTR(interval, 0644, led_interval_show, led_interval_store_island);

/* here's the real work! */
static void onudev_trig_timer(struct timer_list *t)
{
	struct led_onu_data *trigger_data = timer_container_of(trigger_data, t, timer);
	const struct onu_notifier_device_stats *dev_stats;
	unsigned new_activity;

	gpon_island_assert("onu led trigger timer");	/* armed only on the island (the stores above) */

	write_lock(&trigger_data->lock);	/* softirq: BHs are off already */

	if (trigger_data->onu_dev == NULL) {	/* tested under the lock: deactivate may clear it from another CPU */ /*@ under the lock: #FAITHFUL-DEVIATION(gpon smp real locks) */
		write_unlock(&trigger_data->lock);
		return;
	}

	trigger_data->link_up = (onu_get_flags(trigger_data->onu_dev) & ONU_LOWER_UP) != 0;

	if (!trigger_data->link_up || (trigger_data->mode & (MODE_TX | MODE_RX)) == 0) {
		/* handle link only LED */
		onu_led_set_brightness(trigger_data->led_cdev, ((trigger_data->mode & MODE_LINK) != 0 && trigger_data->link_up) ? LED_FULL : LED_OFF);
		goto restart;
	}

	dev_stats = onu_get_stats(trigger_data->onu_dev);
	new_activity =
		((trigger_data->mode & MODE_TX) ? dev_stats->tx_packets : 0) +
		((trigger_data->mode & MODE_RX) ? dev_stats->rx_packets : 0);

	if (trigger_data->mode & MODE_LINK) {
		/* base state is ON (link present) */
		/* if there's no link, we don't get this far and the LED is off */

		/* OFF -> ON always */
		/* ON -> OFF on activity */
		if (trigger_data->led_cdev->brightness == LED_OFF) {
			onu_led_set_brightness(trigger_data->led_cdev, LED_FULL);
		} else if (trigger_data->last_activity != new_activity) {
			onu_led_set_brightness(trigger_data->led_cdev, LED_OFF);
		}
	} else {
		/* base state is OFF */
		/* ON -> OFF always */
		/* OFF -> ON on activity */
		if (trigger_data->led_cdev->brightness == LED_FULL) {
			onu_led_set_brightness(trigger_data->led_cdev, LED_OFF);
		} else if (trigger_data->last_activity != new_activity) {
			onu_led_set_brightness(trigger_data->led_cdev, LED_FULL);
		}
	}

	trigger_data->last_activity = new_activity;

restart:
	mod_timer(&trigger_data->timer, jiffies + trigger_data->interval);
	write_unlock(&trigger_data->lock);
}

static int onudev_trig_activate(struct led_classdev *led_cdev)
{
	struct led_onu_data *trigger_data;
	int rc;

	trigger_data = kzalloc(sizeof(struct led_onu_data), GFP_KERNEL);
	if (!trigger_data)
		return -ENOMEM;

	rwlock_init(&trigger_data->lock);

	timer_setup(&trigger_data->timer, onudev_trig_timer, TIMER_PINNED);	/* expires only on the CPU that arms it */

	trigger_data->led_cdev = led_cdev;
	trigger_data->onu_dev = NULL;
	trigger_data->device_name[0] = 0;

	trigger_data->mode = 0;
	trigger_data->interval = msecs_to_jiffies(50);
	trigger_data->link_up = 0;
	trigger_data->last_activity = 0;

	led_cdev->trigger_data = trigger_data;

	rc = device_create_file(led_cdev->dev, &dev_attr_device_name);
	if (rc)
		goto err_out;
	rc = device_create_file(led_cdev->dev, &dev_attr_mode);
	if (rc)
		goto err_out_device_name;
	rc = device_create_file(led_cdev->dev, &dev_attr_interval);
	if (rc)
		goto err_out_mode;

	return 0;

err_out_mode:
	device_remove_file(led_cdev->dev, &dev_attr_mode);
err_out_device_name:
	device_remove_file(led_cdev->dev, &dev_attr_device_name);
err_out:
	led_cdev->trigger_data = NULL;
	kfree(trigger_data);
	return rc;
}

static void onudev_trig_deactivate(struct led_classdev *led_cdev)
{
	struct led_onu_data *trigger_data = led_cdev->trigger_data;

	if (trigger_data) {

		device_remove_file(led_cdev->dev, &dev_attr_device_name);
		device_remove_file(led_cdev->dev, &dev_attr_mode);
		device_remove_file(led_cdev->dev, &dev_attr_interval);

		write_lock_bh(&trigger_data->lock);

		if (trigger_data->onu_dev) {
			#if 0
			dev_put(trigger_data->onu_dev);
			#endif
			trigger_data->onu_dev = NULL;
		}

		write_unlock_bh(&trigger_data->lock);

		timer_delete_sync(&trigger_data->timer);

		kfree(trigger_data);
	}
}

static struct led_trigger onudev_led_trigger = {
	.name     = "onu",
	.activate = onudev_trig_activate,
	.deactivate = onudev_trig_deactivate,
};

static __attribute__((__noipa__)) int __init onudev_trig_init(void)	/* noipa: gpon cpu0 island (its wrapper is the only caller) */
{
	return led_trigger_register(&onudev_led_trigger);
}

static __attribute__((__noipa__)) void __exit onudev_trig_exit(void)	/* noipa: gpon cpu0 island */
{
	led_trigger_unregister(&onudev_led_trigger);
}

/* Registration runs on the GPON CPU too: an LED whose default trigger is "onu" is activated inside
   led_trigger_register(). */
/*@ #FAITHFUL-DEVIATION(gpon cpu0 island): registration runs on the island too, like every GPON module's init/exit — an LED
   whose default trigger is "onu" is activated inside led_trigger_register() */
static long __init onudev_trig_init_on_island(void *arg)
{
	return onudev_trig_init();
}

static int __init onudev_trig_init_island(void)
{
	return (int)gpon_island_call(onudev_trig_init_on_island, NULL, "mod_onu_led_trigger init");
}

static long __exit onudev_trig_exit_on_island(void *arg)
{
	onudev_trig_exit();
	return 0;
}

static void __exit onudev_trig_exit_island(void)
{
	gpon_island_call(onudev_trig_exit_on_island, NULL, "mod_onu_led_trigger exit");
}

module_init(onudev_trig_init_island);
module_exit(onudev_trig_exit_island);

MODULE_AUTHOR("Ralph Hempel <ralph.hempel@lantiq.com>");
MODULE_DESCRIPTION(ONU_LED_TRIGGER_DESC);
MODULE_LICENSE("GPL");

#endif /* #if defined(LINUX) && !defined(ONU_SIMULATION) */
