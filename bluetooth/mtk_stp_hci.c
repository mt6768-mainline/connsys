// SPDX-License-Identifier: GPL-2.0-only
/* Native Bluetooth HCI transport over the MT6768 WMT/STP BT task. */

#include <linux/err.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

#include <net/bluetooth/bluetooth.h>
#include <net/bluetooth/hci_core.h>
#include <net/bluetooth/hci_h4.h>

#include "stp_exp.h"
#include "wmt_exp.h"

#define MTK_STP_TX_RETRY_MS	5
#define MTK_STP_TX_MAX_RETRY_MS	100
#define MTK_STP_TX_TIMEOUT_MS	5000
#define MTK_STP_RX_SIZE		1024
#define MTK_STP_HW_ERROR		0x01

struct mtk_stp_hci {
	struct hci_dev *hdev;
	struct mutex lifecycle_lock; /* Serializes open, close and flush. */
	spinlock_t lock; /* Protects state and gates work scheduling. */
	bool running;
	bool blocked;
	bool tx_paused;
	bool reset_in_progress;
	bool notify_error;
	struct delayed_work rx_work;
	struct delayed_work tx_work;
	struct sk_buff_head txq;
	struct sk_buff *rx_skb;
	unsigned long tx_deadline;
	unsigned int tx_retry_ms;
};

/* WMT/STP unregister drains callbacks before this singleton is freed. */
static struct mtk_stp_hci *mtk_stp_bridge;

static bool mtk_stp_active(struct mtk_stp_hci *bt)
{
	return READ_ONCE(bt->running) && !READ_ONCE(bt->blocked);
}

static void mtk_stp_rx_event(void)
{
	struct mtk_stp_hci *bt = READ_ONCE(mtk_stp_bridge);
	unsigned long flags;

	if (!bt)
		return;
	spin_lock_irqsave(&bt->lock, flags);
	if (bt->running)
		mod_delayed_work(system_wq, &bt->rx_work, 0);
	spin_unlock_irqrestore(&bt->lock, flags);
}

static void mtk_stp_tx_event(void)
{
	struct mtk_stp_hci *bt = READ_ONCE(mtk_stp_bridge);
	unsigned long flags;

	if (!bt)
		return;
	spin_lock_irqsave(&bt->lock, flags);
	if (bt->running && !bt->blocked && !bt->tx_paused)
		mod_delayed_work(system_wq, &bt->tx_work, 0);
	spin_unlock_irqrestore(&bt->lock, flags);
}

static void mtk_stp_reset_event(ENUM_WMTDRV_TYPE_T src,
				ENUM_WMTDRV_TYPE_T dst,
				ENUM_WMTMSG_TYPE_T type, void *data, u32 len)
{
	struct mtk_stp_hci *bt = READ_ONCE(mtk_stp_bridge);
	ENUM_WMTRSTMSG_TYPE_T msg;
	unsigned long flags;

	if (!bt || type != WMTMSG_TYPE_RESET || !data || len != sizeof(msg))
		return;
	memcpy(&msg, data, sizeof(msg));
	spin_lock_irqsave(&bt->lock, flags);
	if (!bt->running)
		goto unlock;
	if (msg == WMTRSTMSG_RESET_START) {
		WRITE_ONCE(bt->blocked, true);
		bt->reset_in_progress = true;
		bt->notify_error = false;
	} else if ((msg == WMTRSTMSG_RESET_END ||
		    msg == WMTRSTMSG_RESET_END_FAIL) && bt->reset_in_progress) {
		bt->reset_in_progress = false;
		bt->notify_error = true;
		mod_delayed_work(system_wq, &bt->rx_work, 0);
	}
unlock:
	spin_unlock_irqrestore(&bt->lock, flags);
}

static void mtk_stp_transport_error(struct mtk_stp_hci *bt, int err)
{
	unsigned long flags;

	bt_dev_err(bt->hdev, "STP transmit failed (%d)", err);
	bt->hdev->stat.err_tx++;
	spin_lock_irqsave(&bt->lock, flags);
	if (bt->running && !bt->blocked) {
		WRITE_ONCE(bt->blocked, true);
		bt->notify_error = true;
		mod_delayed_work(system_wq, &bt->rx_work, 0);
	}
	spin_unlock_irqrestore(&bt->lock, flags);
}

static int mtk_stp_recv_event(struct hci_dev *hdev, struct sk_buff *skb)
{
	struct hci_event_hdr *hdr;
	struct hci_ev_cmd_complete *cc;
	struct hci_rp_read_local_commands *rp;

	if (skb_headlen(skb) >= sizeof(*hdr) + sizeof(*cc) + sizeof(*rp)) {
		hdr = (struct hci_event_hdr *)skb->data;
		if (hdr->evt == HCI_EV_CMD_COMPLETE) {
			cc = (struct hci_ev_cmd_complete *)(hdr + 1);
			if (le16_to_cpu(cc->opcode) == HCI_OP_READ_LOCAL_COMMANDS) {
				rp = (struct hci_rp_read_local_commands *)(cc + 1);
				/* MT6768 advertises 0x0c5a here but answers with Command Status. */
				if (!rp->status)
					rp->commands[18] &= ~BIT(2);
			}
		}
	}

	return hci_recv_frame(hdev, skb);
}

static const struct h4_recv_pkt mtk_stp_recv_pkts[] = {
	{ H4_RECV_ACL,   .recv = hci_recv_frame },
	{ H4_RECV_SCO,   .recv = hci_recv_frame },
	{ H4_RECV_EVENT, .recv = mtk_stp_recv_event },
	{ H4_RECV_ISO,   .recv = hci_recv_frame },
};

static void mtk_stp_rx_work(struct work_struct *work)
{
	struct mtk_stp_hci *bt = container_of(to_delayed_work(work),
					   struct mtk_stp_hci, rx_work);
	struct sk_buff *skb;
	unsigned long flags;
	u8 buffer[MTK_STP_RX_SIZE];
	bool notify;
	int len;

	spin_lock_irqsave(&bt->lock, flags);
	notify = bt->running && bt->notify_error;
	bt->notify_error = false;
	spin_unlock_irqrestore(&bt->lock, flags);
	if (notify) {
		skb = bt_skb_alloc(HCI_EVENT_HDR_SIZE + 1, GFP_KERNEL);
		if (!skb) {
			spin_lock_irqsave(&bt->lock, flags);
			if (bt->running) {
				bt->notify_error = true;
				queue_delayed_work(system_wq, &bt->rx_work,
						   msecs_to_jiffies(20));
			}
			spin_unlock_irqrestore(&bt->lock, flags);
			return;
		}
		hci_skb_pkt_type(skb) = HCI_EVENT_PKT;
		skb_put_u8(skb, HCI_EV_HARDWARE_ERROR);
		skb_put_u8(skb, 1);
		skb_put_u8(skb, MTK_STP_HW_ERROR);
		hci_recv_frame(bt->hdev, skb);
	}
	while (mtk_stp_active(bt)) {
		len = mtk_wcn_stp_receive_data(buffer, sizeof(buffer), BT_TASK_INDX);
		if (len <= 0) {
			if (len < 0)
				bt->hdev->stat.err_rx++;
			break;
		}
		if (!mtk_stp_active(bt))
			break;
		bt->hdev->stat.byte_rx += len;
		bt->rx_skb = h4_recv_skb(bt->hdev, NULL, NULL, bt->rx_skb,
					 buffer, len, mtk_stp_recv_pkts,
					 ARRAY_SIZE(mtk_stp_recv_pkts));
		if (IS_ERR(bt->rx_skb)) {
			bt_dev_err_ratelimited(bt->hdev, "Invalid STP H4 data (%ld)",
					       PTR_ERR(bt->rx_skb));
			bt->hdev->stat.err_rx++;
			bt->rx_skb = NULL;
		}
		cond_resched();
	}
}

static void mtk_stp_tx_work(struct work_struct *work)
{
	struct mtk_stp_hci *bt = container_of(to_delayed_work(work),
					   struct mtk_stp_hci, tx_work);
	struct sk_buff *skb;
	unsigned long flags;
	int ret;

	while (mtk_stp_active(bt) && !READ_ONCE(bt->tx_paused)) {
		skb = skb_dequeue(&bt->txq);
		if (!skb)
			return;
		ret = mtk_wcn_stp_send_data(skb->data, skb->len, BT_TASK_INDX);
		if (ret == skb->len) {
			bt->hdev->stat.byte_tx += ret;
			bt->tx_deadline = 0;
			bt->tx_retry_ms = MTK_STP_TX_RETRY_MS;
			kfree_skb(skb);
			cond_resched();
			continue;
		}
		if (ret && ret != -EAGAIN && ret != -ENOSPC && ret != -EBUSY) {
			kfree_skb(skb);
			mtk_stp_transport_error(bt, ret < 0 ? ret : -EIO);
			return;
		}
		if (!bt->tx_deadline)
			bt->tx_deadline = jiffies + msecs_to_jiffies(MTK_STP_TX_TIMEOUT_MS);
		if (time_after_eq(jiffies, bt->tx_deadline)) {
			kfree_skb(skb);
			mtk_stp_transport_error(bt, -ETIMEDOUT);
			return;
		}
		/* STP accepts a complete H4 packet, or zero bytes for backpressure. */
		spin_lock_irqsave(&bt->lock, flags);
		skb_queue_head(&bt->txq, skb);
		if (bt->running && !bt->blocked && !bt->tx_paused)
			queue_delayed_work(system_wq, &bt->tx_work,
					   msecs_to_jiffies(bt->tx_retry_ms));
		spin_unlock_irqrestore(&bt->lock, flags);
		bt->tx_retry_ms = min(bt->tx_retry_ms * 2, MTK_STP_TX_MAX_RETRY_MS);
		return;
	}
}

static int mtk_stp_open(struct hci_dev *hdev)
{
	struct mtk_stp_hci *bt = hci_get_drvdata(hdev);
	unsigned long flags;
	int ret;

	mutex_lock(&bt->lifecycle_lock);
	if (bt->running) {
		ret = -EBUSY;
		goto unlock;
	}
	ret = mtk_wcn_stp_register_event_cb(BT_TASK_INDX, mtk_stp_rx_event);
	if (ret)
		goto unlock;
	ret = mtk_wcn_stp_register_tx_event_cb(BT_TASK_INDX, mtk_stp_tx_event);
	if (ret)
		goto unregister_rx;
	/* Unlike STP registration, WMT returns one on success. */
	if (mtk_wcn_wmt_msgcb_reg(WMTDRV_TYPE_BT, mtk_stp_reset_event) != 1) {
		ret = -EBUSY;
		goto unregister_tx;
	}
	/* WMT owns the firmware download and shared connectivity power. */
	if (!mtk_wcn_wmt_func_on(WMTDRV_TYPE_BT)) {
		ret = -EIO;
		goto unregister_reset;
	}
	/* The legacy BlueZ path bypasses the STP ring and strips the H4 type. */
	mtk_wcn_stp_set_bluez(0);
	bt->tx_deadline = 0;
	bt->tx_retry_ms = MTK_STP_TX_RETRY_MS;
	spin_lock_irqsave(&bt->lock, flags);
	WRITE_ONCE(bt->blocked, false);
	WRITE_ONCE(bt->tx_paused, false);
	bt->reset_in_progress = false;
	bt->notify_error = false;
	WRITE_ONCE(bt->running, true);
	mod_delayed_work(system_wq, &bt->rx_work, 0);
	spin_unlock_irqrestore(&bt->lock, flags);
	ret = 0;
	goto unlock;

unregister_reset:
	mtk_wcn_wmt_msgcb_unreg(WMTDRV_TYPE_BT);
unregister_tx:
	mtk_wcn_stp_register_tx_event_cb(BT_TASK_INDX, NULL);
unregister_rx:
	mtk_wcn_stp_register_event_cb(BT_TASK_INDX, NULL);
unlock:
	mutex_unlock(&bt->lifecycle_lock);
	return ret;
}

static int mtk_stp_close(struct hci_dev *hdev)
{
	struct mtk_stp_hci *bt = hci_get_drvdata(hdev);
	unsigned long flags;
	int ret = 0;

	mutex_lock(&bt->lifecycle_lock);
	spin_lock_irqsave(&bt->lock, flags);
	if (!bt->running) {
		spin_unlock_irqrestore(&bt->lock, flags);
		goto unlock;
	}
	WRITE_ONCE(bt->running, false);
	spin_unlock_irqrestore(&bt->lock, flags);
	/* Each unregister synchronizes with callbacks in the common driver. */
	mtk_wcn_wmt_msgcb_unreg(WMTDRV_TYPE_BT);
	mtk_wcn_stp_register_tx_event_cb(BT_TASK_INDX, NULL);
	mtk_wcn_stp_register_event_cb(BT_TASK_INDX, NULL);
	cancel_delayed_work_sync(&bt->tx_work);
	cancel_delayed_work_sync(&bt->rx_work);
	skb_queue_purge(&bt->txq);
	kfree_skb(bt->rx_skb);
	bt->rx_skb = NULL;
	if (!mtk_wcn_wmt_func_off(WMTDRV_TYPE_BT)) {
		bt_dev_err(hdev, "WMT Bluetooth power off failed");
		ret = -EIO;
	}
unlock:
	mutex_unlock(&bt->lifecycle_lock);
	return ret;
}

static int mtk_stp_flush(struct hci_dev *hdev)
{
	struct mtk_stp_hci *bt = hci_get_drvdata(hdev);
	unsigned long flags;

	mutex_lock(&bt->lifecycle_lock);
	spin_lock_irqsave(&bt->lock, flags);
	WRITE_ONCE(bt->tx_paused, true);
	spin_unlock_irqrestore(&bt->lock, flags);
	cancel_delayed_work_sync(&bt->tx_work);
	skb_queue_purge(&bt->txq);
	bt->tx_deadline = 0;
	bt->tx_retry_ms = MTK_STP_TX_RETRY_MS;
	spin_lock_irqsave(&bt->lock, flags);
	WRITE_ONCE(bt->tx_paused, false);
	spin_unlock_irqrestore(&bt->lock, flags);
	mutex_unlock(&bt->lifecycle_lock);
	return 0;
}

static int mtk_stp_send(struct hci_dev *hdev, struct sk_buff *skb)
{
	struct mtk_stp_hci *bt = hci_get_drvdata(hdev);
	unsigned long flags;
	u8 type = hci_skb_pkt_type(skb);
	int ret;

	if (type != HCI_COMMAND_PKT && type != HCI_ACLDATA_PKT &&
	    type != HCI_SCODATA_PKT && type != HCI_ISODATA_PKT)
		return -EILSEQ;
	ret = skb_cow_head(skb, 1);
	if (ret)
		return ret;
	spin_lock_irqsave(&bt->lock, flags);
	if (!bt->running || bt->blocked || bt->tx_paused) {
		spin_unlock_irqrestore(&bt->lock, flags);
		return -EBUSY;
	}
	*(u8 *)skb_push(skb, 1) = type;
	skb_queue_tail(&bt->txq, skb);
	queue_delayed_work(system_wq, &bt->tx_work, 0);
	switch (type) {
	case HCI_COMMAND_PKT:
		hdev->stat.cmd_tx++;
		break;
	case HCI_ACLDATA_PKT:
		hdev->stat.acl_tx++;
		break;
	case HCI_SCODATA_PKT:
		hdev->stat.sco_tx++;
		break;
	case HCI_ISODATA_PKT:
		break;
	}
	spin_unlock_irqrestore(&bt->lock, flags);
	return 0;
}

static int __init mtk_stp_hci_init(void)
{
	struct mtk_stp_hci *bt;
	struct hci_dev *hdev;
	int ret;

	bt = kzalloc_obj(*bt, GFP_KERNEL);
	if (!bt)
		return -ENOMEM;
	hdev = hci_alloc_dev();
	if (!hdev) {
		kfree(bt);
		return -ENOMEM;
	}
	bt->hdev = hdev;
	mutex_init(&bt->lifecycle_lock);
	spin_lock_init(&bt->lock);
	skb_queue_head_init(&bt->txq);
	INIT_DELAYED_WORK(&bt->rx_work, mtk_stp_rx_work);
	INIT_DELAYED_WORK(&bt->tx_work, mtk_stp_tx_work);
	hci_set_drvdata(hdev, bt);
	hdev->bus = HCI_UART;
	hdev->manufacturer = 70;
	hdev->open = mtk_stp_open;
	hdev->close = mtk_stp_close;
	hdev->flush = mtk_stp_flush;
	hdev->send = mtk_stp_send;
	WRITE_ONCE(mtk_stp_bridge, bt);
	ret = hci_register_dev(hdev);
	if (ret < 0) {
		WRITE_ONCE(mtk_stp_bridge, NULL);
		hci_free_dev(hdev);
		kfree(bt);
	}
	return ret;
}

static void __exit mtk_stp_hci_exit(void)
{
	struct mtk_stp_hci *bt = READ_ONCE(mtk_stp_bridge);

	hci_unregister_dev(bt->hdev);
	mtk_stp_close(bt->hdev);
	WRITE_ONCE(mtk_stp_bridge, NULL);
	hci_free_dev(bt->hdev);
	kfree(bt);
}

module_init(mtk_stp_hci_init);
module_exit(mtk_stp_hci_exit);

MODULE_DESCRIPTION("MediaTek MT6768 native HCI over WMT/STP");
MODULE_LICENSE("GPL");
