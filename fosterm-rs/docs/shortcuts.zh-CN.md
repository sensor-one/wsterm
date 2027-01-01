# 终端与外层快捷键

普通 Shell 使用下列默认键。进入备用屏幕、鼠标跟踪、Kitty 键盘协议或 modifyOtherKeys 模式后，外层快捷键让给终端，此时可通过菜单操作窗口。会话树、搜索框和其他输入控件自行处理按键。

在 FOSTerm 数据目录创建 UTF-8 文件 shortcuts.conf，重启后生效。默认目录为 %LOCALAPPDATA%\FOSTerm，设置了 FOSTERM_DATA_DIR 时使用该目录。只需写入要改的项目。等号右侧留空可禁用该项。

~~~ini
next=Ctrl+Tab
previous=Ctrl+Shift+Tab
new=Ctrl+Shift+T
close=Ctrl+Shift+W
find=Ctrl+Shift+F
fullscreen=F11
zoom_in=Ctrl+=
zoom_out=Ctrl+-
zoom_reset=Ctrl+0
broadcast=Ctrl+Shift+B
~~~

支持 Ctrl 配合字母、数字、Tab、等号或减号，也支持 F1 至 F12。可加 Shift。配置无效或与其他动作重复时禁用外层快捷键并提示，修改后重启即可。
