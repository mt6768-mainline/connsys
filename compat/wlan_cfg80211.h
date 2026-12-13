/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MT6768_WLAN_CFG80211_H
#define MT6768_WLAN_CFG80211_H

/* Translate current cfg80211 callbacks to the vendor's netdev interface. */
#if KERNEL_VERSION(7, 4, 0) <= LINUX_VERSION_CODE
static int mtk_mainline_add_key(struct wiphy *wiphy, struct wireless_dev *wdev,
		int link_id, u8 index, enum nl80211_key_type type,
		const u8 *mac, struct key_params *params)
{
	if (!wdev->netdev || type == NL80211_KEYTYPE_PEERKEY)
		return -EOPNOTSUPP;
	return mtk_cfg_add_key(wiphy, wdev->netdev, link_id, index,
			type == NL80211_KEYTYPE_PAIRWISE, mac, params);
}

static int mtk_mainline_get_key(struct wiphy *wiphy, struct wireless_dev *wdev,
		int link_id, u8 index, enum nl80211_key_type type,
		const u8 *mac, void *cookie,
		void (*callback)(void *cookie, struct key_params *params))
{
	if (!wdev->netdev || type == NL80211_KEYTYPE_PEERKEY)
		return -EOPNOTSUPP;
	return mtk_cfg_get_key(wiphy, wdev->netdev, link_id, index,
			type == NL80211_KEYTYPE_PAIRWISE, mac, cookie, callback);
}

static int mtk_mainline_del_key(struct wiphy *wiphy, struct wireless_dev *wdev,
		int link_id, u8 index, enum nl80211_key_type type, const u8 *mac)
{
	if (!wdev->netdev || type == NL80211_KEYTYPE_PEERKEY)
		return -EOPNOTSUPP;
	return mtk_cfg_del_key(wiphy, wdev->netdev, link_id, index,
			type == NL80211_KEYTYPE_PAIRWISE, mac);
}

static int mtk_mainline_set_default_mgmt_key(struct wiphy *wiphy,
		struct wireless_dev *wdev, int link_id, u8 index)
{
	if (!wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_set_default_mgmt_key(wiphy, wdev->netdev, link_id, index);
}

static int mtk_mainline_get_station(struct wiphy *wiphy,
		struct wireless_dev *wdev, const u8 *mac, struct station_info *info)
{
	if (!wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_get_station(wiphy, wdev->netdev, mac, info);
}

static int mtk_mainline_change_station(struct wiphy *wiphy,
		struct wireless_dev *wdev, const u8 *mac,
		struct station_parameters *params)
{
	if (!wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_change_station(wiphy, wdev->netdev, mac, params);
}

static int mtk_mainline_add_station(struct wiphy *wiphy,
		struct wireless_dev *wdev, const u8 *mac,
		struct station_parameters *params)
{
	if (!wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_add_station(wiphy, wdev->netdev, mac, params);
}

static int mtk_mainline_del_station(struct wiphy *wiphy,
		struct wireless_dev *wdev, struct station_del_parameters *params)
{
	if (!wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_del_station(wiphy, wdev->netdev, params);
}

static int mtk_mainline_remain_on_channel(struct wiphy *wiphy,
		struct wireless_dev *wdev, struct ieee80211_channel *chan,
		unsigned int duration, u64 cookie, const u8 *rx_addr)
{
	/* This firmware cannot change the receive address for a ROC request. */
	if (rx_addr && !ether_addr_equal(rx_addr, wdev_address(wdev)))
		return -EOPNOTSUPP;
	return mtk_cfg_remain_on_channel(wiphy, wdev, chan, duration, &cookie);
}

static int mtk_mainline_mgmt_tx(struct wiphy *wiphy, struct wireless_dev *wdev,
		struct cfg80211_mgmt_tx_params *params, u64 cookie)
{
	return mtk_cfg_mgmt_tx(wiphy, wdev, params, &cookie);
}

static int mtk_mainline_set_wiphy_params(struct wiphy *wiphy, int radio_idx,
		u32 changed)
{
	if (radio_idx >= 0)
		return -EOPNOTSUPP;
	return mtk_cfg_set_wiphy_params(wiphy, changed);
}

static int mtk_mainline_set_txpower(struct wiphy *wiphy,
		struct wireless_dev *wdev, int radio_idx,
		enum nl80211_tx_power_setting type, int mbm)
{
	if (radio_idx >= 0 || !wdev || !wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_set_txpower(wiphy, wdev, type, mbm);
}

static int mtk_mainline_get_txpower(struct wiphy *wiphy,
		struct wireless_dev *wdev, int radio_idx, unsigned int link_id,
		int *dbm)
{
	if (radio_idx >= 0 || link_id || !wdev || !wdev->netdev)
		return -EOPNOTSUPP;
	return mtk_cfg_get_txpower(wiphy, wdev, dbm);
}

#define mtk_cfg_add_key mtk_mainline_add_key
#define mtk_cfg_get_key mtk_mainline_get_key
#define mtk_cfg_del_key mtk_mainline_del_key
#define mtk_cfg_set_default_mgmt_key mtk_mainline_set_default_mgmt_key
#define mtk_cfg_get_station mtk_mainline_get_station
#define mtk_cfg_change_station mtk_mainline_change_station
#define mtk_cfg_add_station mtk_mainline_add_station
#define mtk_cfg_del_station mtk_mainline_del_station
#define mtk_cfg_remain_on_channel mtk_mainline_remain_on_channel
#define mtk_cfg_mgmt_tx mtk_mainline_mgmt_tx
#define mtk_cfg_set_wiphy_params mtk_mainline_set_wiphy_params
#define mtk_cfg_set_txpower mtk_mainline_set_txpower
#define mtk_cfg_get_txpower mtk_mainline_get_txpower
#endif
#endif
