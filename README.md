# 粉色单词口袋 · Pink Vocab Pocket

[中文](README.md) · [English](README.en.md)

把 AI Passport 变成一台离线单词小口袋：每次背一小组，错词再练，按间隔复习慢慢记牢。粉色界面配双角色轮播，主页显示日期、时间、学习日与电量。

![封面插画，非实机截图](docs/assets/pink-vocab-pocket-cover.png)

## 能做什么

- 内置雅思 5040 词和高频分级 3200 词；词库随固件提供，背词不需要联网、账号或 API。
- 看英文和音标，四选一选中文释义。当前版本无发音。
- 普通学习每组最多 20 个基础词，复习与新词交错。两类都充足时通常是 14 个复习和 6 个新词；不足时另一类补足。
- 新词按高、中、低词频段混合；词频只是难度近似，不是官方等级。高频分级为通用词表，不是新概念教材词库。
- 每个错词在本组末尾再练一次；末尾再错不无限追加，继续保留到期复习。
- 独立错题集跟随当前词书，每次最多练 10 个到期词，再加一次末尾错词复习。按 1、2、4、7、15、30 天间隔逐步安排，后续答错重新开始。同组纠错成功只排到明天，不跳级。
- 普通学习和错题集分别保存未完成题组，每答一题保存进度。旧版没有记录的完整错误历史无法恢复，新版答错自动收录。
- USB 校时后按北京时间零点换学习日；电池供电下深睡继续计时。硬关机或电池耗尽后需重新 USB 校时。

## 第一次使用

安装后开机，在主页用上/下选择“开始学习”，按确认开始。上/下移动答案，确认作答；错误时显示正确释义，再按确认继续。做完基础题进入末尾“错题”阶段。

主页“错题集”可查看总量与到期数，按“开始复习”每次练最多 10 个到期词。没有到期词时不会强制提前刷词。“词书”切换两本词库，“设置”调整每天新词目标。长按确认在学习/错题/设置页返回主页；主页长按确认进入深睡，任意学习键唤醒。45 秒无操作降亮，3 分钟无操作深睡。机身电源键为硬关机，不能保住断电时长。

### USB 校时

唤醒并连接 Mac 后运行：

```bash
python3 tools/sync_time.py
python3 tools/sync_time.py --status
```

`USB_TIME_OK` 表示校时成功，状态中的 `valid=1` 表示时钟有效。脚本不翻转 DTR/RTS；无需第三方 Python 包。当前自动端口发现针对 macOS，其他类 Unix 系统可指定 `--port`；Windows 校时脚本尚未适配。未校时时主页显示 `--/-- --:--`，已背进度仍保留。

## 构建与检查

硬件：FoloToy AI Passport，ESP32-C3、8 MB Flash、无 PSRAM。使用三键，不依赖 Motion 传感器；实际设备验证为标准版。依赖锁文件包含在仓库中。

激活 ESP-IDF **5.5.3** 后：

```bash
git clone https://github.com/haimo-hue/pink-vocab-pocket.git
cd pink-vocab-pocket
bash tools/test_vocab.sh
./tools/validate.sh --firmware
```

词库和子集字库已生成并包含，无需先下载原始词典或字体。`tools/build_vocab.py` 可从仓库 TSV 重建词包；重新生成字体需要 `fontTools`、Node 的 `lv_font_conv` 及 Noto Sans CJK/DejaVu 字体，见脚本中的默认路径。

## 安装与进度

首装使用校验通过的 `FoloToy-AI-Passport-full.bin` 从 `0x0` 写入。完整镜像会覆盖启动程序和分区表，从其他玩法迁移前应备份设备，不能保证其旧存档兼容。

**本项目兼容版本更新如需保留进度，只能在核对分区相同并备份最新 NVS 后，将匹配的应用镜像写到 `0x20000`。不要用全量镜像代替。** 当前分区：NVS `0x9000/0x10000`，PHY `0x19000/0x1000`，应用 `0x20000/0x7e0000`。不要执行整片擦除。

## 验证范围

- Build：ESP-IDF 5.5.3 构建、分区及合并固件校验通过。
- Host tests：抽题、实际 8240 词条出题、间隔复习、错题末尾重练、双会话保存/恢复、旧 checkpoint 迁移和写入失败测试通过。
- Device tests：标准版已烧录；启动、USB 校时、原学习元数据与 5040 词状态逐字节保留、新存储格式落盘已验证。先前版本深睡保时已实测。
- Unverified：新增错题集全流程尚未逐项实机验收；Motion 版实机、长期过夜换日、低电量及电流仪表测试未验证。首发体验版；封面为 AI 插画，不是设备实拍。静态门禁通过，actionlint 离线跳过。

## 来源与许可

基于 [FoloToy/ai-passport](https://github.com/FoloToy/ai-passport)，保留上游 MIT 许可和 BSP。词表来自 [ECDICT](https://github.com/skywind3000/ECDICT)，字体由 Noto Sans CJK 与 DejaVu 子集生成；许可证随源码提供。现有角色为 Hello Kitty/Kuromi 主题插画，相关角色及标识归各自权利人，不代表官方合作，角色素材不纳入项目 MIT 授权。详见 [素材与第三方说明](docs/assets/third-party-notices.zh_CN.md)。

源码与固件不包含开发者的设备全量备份、学习存档、串口日志或发布授权凭据。

## 独立英文默认构建

海外版运行 `bash tools/build_english.sh`，使用 `sdkconfig.defaults.en`，输出到 `build/en` 与 `build/firmware-en`，不会覆盖中文构建。英文菜单使用较小的界面字体；题目的中文释义仍用原字库。两版按键和存档格式相同。
