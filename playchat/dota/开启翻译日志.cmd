@echo off
chcp 65001 >nul
set "D=%LOCALAPPDATA%\PlayChatIME\data"
if not exist "%D%" mkdir "%D%"
type nul > "%D%\translation-log.on"
echo 已开启翻译日志（保存在本电脑；走云端的长句也会在 PlayChat 中转服务器留一份，用于改进模型）：
echo %D%\translation-log.jsonl
echo 下一句翻译起生效。打完游戏可把这个文件发给开发者用于改进模型。
pause
