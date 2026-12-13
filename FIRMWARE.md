```sh
firmware_source=stock/vendor/firmware
sudo install -d /lib/firmware
find "$firmware_source" -maxdepth 1 -type f \( -name 'soc1_0*.bin' -o -name 'WIFI_RAM_CODE_soc1_0*' -o -name 'WMT_SOC.cfg' -o -name 'wifi.cfg' \) -exec sudo install -m 0644 -t /lib/firmware {} +
sudo install -m 0600 stock/nvdata/APCFG/APRDEB/WIFI /lib/firmware/mt6768-WIFI
```
