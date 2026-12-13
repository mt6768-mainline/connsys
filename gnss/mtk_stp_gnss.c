// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek MT6768 native GNSS driver over WMT/STP.
 *
 * Exposes the MT6768 Connsys GPS receiver to the Linux GNSS subsystem
 * (/dev/gnssX) over STP Channel 2.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/delay.h>
#include <linux/err.h>
#include <linux/gnss.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm_wakeup.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

#include "stp_exp.h"
#include "wmt_exp.h"

#define MTK_STP_GNSS_RX_BUF_SIZE 2048

struct mtk_stp_gnss {
	struct gnss_device *gdev;
	struct mutex lifecycle_lock;
	spinlock_t lock;
	bool running;
	bool blocked;
	struct delayed_work rx_work;
	struct wakeup_source *ws;
	u8 rx_buf[MTK_STP_GNSS_RX_BUF_SIZE];
};

static struct mtk_stp_gnss *mtk_stp_gnss_dev;

static void mtk_stp_gnss_rx_event(void)
{
	struct mtk_stp_gnss *gnss = READ_ONCE(mtk_stp_gnss_dev);
	unsigned long flags;

	if (!gnss)
		return;

	spin_lock_irqsave(&gnss->lock, flags);
	if (gnss->running)
		mod_delayed_work(system_wq, &gnss->rx_work, 0);
	spin_unlock_irqrestore(&gnss->lock, flags);
}

static void mtk_stp_gnss_rx_work(struct work_struct *work)
{
	struct mtk_stp_gnss *gnss =
		container_of(work, struct mtk_stp_gnss, rx_work.work);
	int count;

	while (READ_ONCE(gnss->running) && !READ_ONCE(gnss->blocked)) {
		count = mtk_wcn_stp_receive_data(gnss->rx_buf,
						 sizeof(gnss->rx_buf),
						 GPS_TASK_INDX);
		if (count <= 0)
			break;

		gnss_insert_raw(gnss->gdev, gnss->rx_buf, count);
	}
}

static void mtk_stp_gnss_reset_event(ENUM_WMTDRV_TYPE_T src,
				     ENUM_WMTDRV_TYPE_T dst,
				     ENUM_WMTMSG_TYPE_T type,
				     void *data, u32 len)
{
	struct mtk_stp_gnss *gnss = READ_ONCE(mtk_stp_gnss_dev);
	ENUM_WMTRSTMSG_TYPE_T msg;
	unsigned long flags;

	if (!gnss || type != WMTMSG_TYPE_RESET || !data || len != sizeof(msg))
		return;

	memcpy(&msg, data, sizeof(msg));
	spin_lock_irqsave(&gnss->lock, flags);
	if (!gnss->running)
		goto unlock;

	if (msg == WMTRSTMSG_RESET_START) {
		pr_warn("Connsys reset started, pausing GNSS\n");
		WRITE_ONCE(gnss->blocked, true);
	} else if (msg == WMTRSTMSG_RESET_END) {
		pr_info("Connsys reset finished, resuming GNSS\n");
		WRITE_ONCE(gnss->blocked, false);
		mod_delayed_work(system_wq, &gnss->rx_work, 0);
	} else if (msg == WMTRSTMSG_RESET_END_FAIL) {
		pr_err("Connsys reset failed\n");
		WRITE_ONCE(gnss->blocked, true);
	}

unlock:
	spin_unlock_irqrestore(&gnss->lock, flags);
}

static int mtk_stp_gnss_open(struct gnss_device *gdev)
{
	struct mtk_stp_gnss *gnss = gnss_get_drvdata(gdev);
	unsigned long flags;
	int ret;

	mutex_lock(&gnss->lifecycle_lock);
	if (gnss->running) {
		ret = -EBUSY;
		goto unlock;
	}

	ret = mtk_wcn_stp_register_event_cb(GPS_TASK_INDX, mtk_stp_gnss_rx_event);
	if (ret) {
		pr_err("failed to register STP RX callback: %d\n", ret);
		goto unlock;
	}

	if (mtk_wcn_wmt_msgcb_reg(WMTDRV_TYPE_GPS, mtk_stp_gnss_reset_event) != 1) {
		pr_err("failed to register WMT msgcb\n");
		ret = -EBUSY;
		goto unregister_rx;
	}

	if (!mtk_wcn_wmt_func_on(WMTDRV_TYPE_GPS)) {
		pr_err("WMT failed to power on GPS\n");
		ret = -EIO;
		goto unregister_reset;
	}

	spin_lock_irqsave(&gnss->lock, flags);
	WRITE_ONCE(gnss->running, true);
	WRITE_ONCE(gnss->blocked, false);
	spin_unlock_irqrestore(&gnss->lock, flags);

	if (gnss->ws)
		__pm_stay_awake(gnss->ws);

	/* Check for any early data */
	mod_delayed_work(system_wq, &gnss->rx_work, 0);

	pr_info("MT6768 GPS powered on\n");
	ret = 0;
	goto unlock;

unregister_reset:
	mtk_wcn_wmt_msgcb_unreg(WMTDRV_TYPE_GPS);
unregister_rx:
	mtk_wcn_stp_register_event_cb(GPS_TASK_INDX, NULL);
unlock:
	mutex_unlock(&gnss->lifecycle_lock);
	return ret;
}

static void mtk_stp_gnss_close(struct gnss_device *gdev)
{
	struct mtk_stp_gnss *gnss = gnss_get_drvdata(gdev);
	unsigned long flags;

	mutex_lock(&gnss->lifecycle_lock);
	spin_lock_irqsave(&gnss->lock, flags);
	if (!gnss->running) {
		spin_unlock_irqrestore(&gnss->lock, flags);
		mutex_unlock(&gnss->lifecycle_lock);
		return;
	}
	WRITE_ONCE(gnss->running, false);
	spin_unlock_irqrestore(&gnss->lock, flags);

	cancel_delayed_work_sync(&gnss->rx_work);

	mtk_wcn_wmt_func_off(WMTDRV_TYPE_GPS);
	mtk_wcn_stp_register_event_cb(GPS_TASK_INDX, NULL);
	mtk_wcn_wmt_msgcb_unreg(WMTDRV_TYPE_GPS);

	if (gnss->ws)
		__pm_relax(gnss->ws);

	pr_info("MT6768 GPS powered off\n");
	mutex_unlock(&gnss->lifecycle_lock);
}

static int mtk_stp_gnss_write_raw(struct gnss_device *gdev,
				  const unsigned char *buf, size_t count)
{
	struct mtk_stp_gnss *gnss = gnss_get_drvdata(gdev);
	int retries = 5;
	int ret;

	if (!READ_ONCE(gnss->running) || READ_ONCE(gnss->blocked))
		return -EIO;

	while (retries--) {
		ret = mtk_wcn_stp_send_data((PUINT8)buf, count, GPS_TASK_INDX);
		if (ret > 0)
			return ret;
		if (ret < 0)
			return ret;

		/* STP buffer full, briefly sleep and retry */
		msleep(5);
	}

	return -EAGAIN;
}

static const struct gnss_operations mtk_stp_gnss_ops = {
	.open = mtk_stp_gnss_open,
	.close = mtk_stp_gnss_close,
	.write_raw = mtk_stp_gnss_write_raw,
};

static int __init mtk_stp_gnss_init(void)
{
	struct mtk_stp_gnss *gnss;
	struct gnss_device *gdev;
	int ret;

	gnss = kzalloc(sizeof(*gnss), GFP_KERNEL);
	if (!gnss)
		return -ENOMEM;

	gdev = gnss_allocate_device(NULL);
	if (!gdev) {
		kfree(gnss);
		return -ENOMEM;
	}

	gnss->gdev = gdev;
	mutex_init(&gnss->lifecycle_lock);
	spin_lock_init(&gnss->lock);
	INIT_DELAYED_WORK(&gnss->rx_work, mtk_stp_gnss_rx_work);

	gdev->type = GNSS_TYPE_MTK;
	gdev->ops = &mtk_stp_gnss_ops;
	gnss_set_drvdata(gdev, gnss);

	gnss->ws = wakeup_source_register(NULL, "mtk_stp_gnss");

	WRITE_ONCE(mtk_stp_gnss_dev, gnss);

	ret = gnss_register_device(gdev);
	if (ret) {
		pr_err("failed to register GNSS device: %d\n", ret);
		WRITE_ONCE(mtk_stp_gnss_dev, NULL);
		if (gnss->ws)
			wakeup_source_unregister(gnss->ws);
		gnss_put_device(gdev);
		kfree(gnss);
		return ret;
	}

	pr_info("MT6768 GPS/GNSS driver loaded\n");
	return 0;
}

static void __exit mtk_stp_gnss_exit(void)
{
	struct mtk_stp_gnss *gnss = READ_ONCE(mtk_stp_gnss_dev);

	if (!gnss)
		return;

	gnss_deregister_device(gnss->gdev);
	mtk_stp_gnss_close(gnss->gdev);

	WRITE_ONCE(mtk_stp_gnss_dev, NULL);

	if (gnss->ws)
		wakeup_source_unregister(gnss->ws);

	gnss_put_device(gnss->gdev);
	kfree(gnss);

	pr_info("MT6768 GPS/GNSS driver unloaded\n");
}

module_init(mtk_stp_gnss_init);
module_exit(mtk_stp_gnss_exit);

MODULE_DESCRIPTION("MediaTek MT6768 native GNSS over WMT/STP");
MODULE_AUTHOR("MediaTek Porting Team");
MODULE_LICENSE("GPL");
