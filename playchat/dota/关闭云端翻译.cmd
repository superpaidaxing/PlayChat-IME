@echo off
chcp 65001 >nul
set "D=%LOCALAPPDATA%\PlayChatIME\data"
if not exist "%D%" mkdir "%D%"
type nul > "%D%\cloud-off"
echo 已关闭云端增强：之后所有句子只用本机模型翻译，不联网。
echo 想恢复请运行“开启云端翻译.cmd”。
pause
