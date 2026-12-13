```sh
modprobe wlan_drv_gen4m_6768
```

Connect:
```sh
/etc/init.d/S30dbus-daemon start
/etc/init.d/S40iwd start
iwctl device list
iwctl station wlan0 scan
iwctl station wlan0 get-networks
iwctl station wlan0 connect TP-Link_6689_5G
```

IP:
```sh
udhcpc -i wlan0 -n -q -s /usr/sbin/mt6768-wifi-dhcp
iw dev wlan0 link
ping -I wlan0 -c 5 1.1.1.1
```

OR use networkmanager.

Status: works, 13 MB/s
