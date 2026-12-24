# 05_Spec_Analyzer

[English](README.md) | [简体中文](README_ZH.md)

## 功能

通过 ES7210 采集板载麦克风，实时绘制音频频谱。

## 硬件需求

- ESP32-S3-Touch-AMOLED-2.06 开发板

## 怎么运行

```bash
python -m pip install --upgrade esp-bmgr-assist
idf.py bmgr -b esp32_s3_touch_amoled_2_06
idf.py set-target esp32s3 build flash monitor
```

## 预期现象

屏幕显示彩色柱状条，随开发板附近的声音起伏。

## 常见问题

暂无。
