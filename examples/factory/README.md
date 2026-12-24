# Factory Firmware Source

[简体中文](README_ZH.md)

This ESP-IDF project builds the firmware the board ships with: the ESP-Brookesia
application launcher with its built-in apps.

CI builds it with the ESP-IDF version set in `.github/product.json`. The tested,
ready-to-flash image is in the [`firmware`](../../firmware/) folder.

To build it locally with that ESP-IDF version, run from the repository root:

```bash
python -m pip install --upgrade esp-bmgr-assist
idf.py -C examples/factory bmgr -b esp32_s3_touch_amoled_2_06
idf.py -C examples/factory set-target esp32s3 build
```
