```sh
modprobe mtk_stp_hci

/etc/init.d/S30dbus-daemon start
/etc/init.d/S40bluetoothd start
/etc/init.d/S41bluealsa start
```

```sh
bluetoothctl
```
Inside `bluetoothctl`:
```text
power on
agent NoInputNoOutput
default-agent
scan bredr
```

```text
scan off
pair MAC
trust MAC
connect MAC
```

Check BlueALSA PCMs:
```sh
bluealsa-cli status
bluealsa-cli -v list-pcms
```
