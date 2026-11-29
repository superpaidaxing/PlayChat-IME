@echo off
chcp 65001 >nul
del "%LOCALAPPDATA%\PlayChatIME\data\translation-log.on" 2>nul
echo 已关闭翻译日志。已记录的内容仍在数据目录，可自行删除。
pause
