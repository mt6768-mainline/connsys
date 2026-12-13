Linux source is expected to be a sibling to this directory and named `linux`. You can override this using `KDIR` parameter.

Build:
```sh
make -C path/to/this/clone -j12
```

```sh
make -C path/to/this/clone modules DTB=mediatek/mt6768-realme-monet.dtb
make -C path/to/this/clone modules_install INSTALL_MOD_PATH="$PWD/wifi/staging" INSTALL_MOD_STRIP=1
```

Use dtb with `-wifi` suffix with overlay applied.

Version check:
```sh
cat /sys/module/wmt_drv/srcversion
```

Start:
```sh
modprobe wlan_drv_gen4m_6768
iw dev
```
